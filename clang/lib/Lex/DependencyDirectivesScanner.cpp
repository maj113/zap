//===- DependencyDirectivesScanner.cpp ------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// Scans the start of a source buffer for C++20 module directives.
///
//===----------------------------------------------------------------------===//

#include "clang/Lex/DependencyDirectivesScanner.h"
#include "clang/Basic/CharInfo.h"
#include "clang/Lex/Lexer.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringMap.h"
#include <optional>

using namespace clang;
using namespace clang::dependency_directives_scan;
using namespace llvm;

namespace {

struct DirectiveWithTokens {
  DirectiveKind Kind;
  unsigned NumTokens;

  DirectiveWithTokens(DirectiveKind Kind, unsigned NumTokens)
      : Kind(Kind), NumTokens(NumTokens) {}
};

enum class CXX20ModuleDirectiveKind {
  None,
  GlobalModuleFragment,
  NamedModuleDeclaration,
  ImportDeclaration,
};

static CXX20ModuleDirectiveKind scanFirstCXX20ModuleDirective(StringRef Source);

/// Lexes the C++20 module directives at the start of a source buffer.
struct Scanner {
  Scanner(StringRef Input,
          SmallVectorImpl<dependency_directives_scan::Token> &Tokens)
      : Input(Input), Tokens(Tokens), LangOpts(getLangOptsForScanning()),
        TheLexer(SourceLocation(), LangOpts, Input.begin(), Input.begin(),
                 Input.end()) {}

  static LangOptions getLangOptsForScanning() {
    LangOptions LangOpts;
    // Set the lexer to use 'tok::at' for '@', instead of 'tok::unknown'.
    LangOpts.ObjC = true;
    LangOpts.LineComment = true;
    LangOpts.RawStringLiterals = true;
    LangOpts.AllowLiteralDigitSeparator = true;
    // FIXME: we do not enable C11 or C++11, so we are missing u/u8/U"".
    return LangOpts;
  }

  friend CXX20ModuleDirectiveKind
  scanFirstCXX20ModuleDirective(StringRef Source);
  friend bool clang::isPreprocessedModuleFile(StringRef Source);

private:
  /// Lexes next token and advances \p First and the \p Lexer.
  [[nodiscard]] dependency_directives_scan::Token &
  lexToken(const char *&First, const char *const End);

  void skipLine(const char *&First, const char *const End);

  /// Returns the spelling of a string literal or identifier after performing
  /// any processing needed to handle \c clang::Token::NeedsCleaning.
  StringRef cleanStringIfNeeded(const dependency_directives_scan::Token &Tok);

  /// Lexes next token and if it is identifier returns its string, otherwise
  /// it skips the current line and returns \p std::nullopt.
  ///
  /// In any case (whatever the token kind) \p First and the \p Lexer will
  /// advance beyond the token.
  [[nodiscard]] std::optional<StringRef>
  tryLexIdentifierOrSkipLine(const char *&First, const char *const End);

  /// Used when it is certain that next token is an identifier.
  [[nodiscard]] StringRef lexIdentifier(const char *&First,
                                        const char *const End);

  [[nodiscard]] bool lexModule(const char *&First, const char *const End);
  [[nodiscard]] bool lexModuleDirectiveBody(DirectiveKind Kind,
                                            const char *&First,
                                            const char *const End);
  void lexPPDirectiveBody(const char *&First, const char *const End);

  void pushDirective(DirectiveKind Kind) {
    Tokens.append(CurDirToks);
    DirsWithToks.emplace_back(Kind, CurDirToks.size());
    CurDirToks.clear();
  }

  unsigned getOffsetAt(const char *CurPtr) const {
    return CurPtr - Input.data();
  }

  StringMap<char> SplitIds;
  StringRef Input;
  SmallVectorImpl<dependency_directives_scan::Token> &Tokens;

  /// Keeps track of the tokens for the currently lexed directive. Once a
  /// directive is fully lexed and "committed" then the tokens get appended to
  /// \p Tokens and \p CurDirToks is cleared for the next directive.
  SmallVector<dependency_directives_scan::Token, 32> CurDirToks;
  /// The directives that were lexed along with the number of tokens that each
  /// directive contains.
  SmallVector<DirectiveWithTokens, 64> DirsWithToks;
  LangOptions LangOpts;
  Lexer TheLexer;
};

} // end anonymous namespace

static void skipOverSpaces(const char *&First, const char *const End) {
  while (First != End && isHorizontalWhitespace(*First))
    ++First;
}

// Move back by one character, skipping escaped newlines (backslash + \n)
static char previousChar(const char *First, const char *&Current) {
  assert(Current > First);
  --Current;
  while (Current > First && isVerticalWhitespace(*Current)) {
    // Check if the previous character is a backslash
    if (Current > First && *(Current - 1) == '\\') {
      // Use Lexer's getEscapedNewLineSize to get the size of the escaped
      // newline
      unsigned EscapeSize = Lexer::getEscapedNewLineSize(Current);
      if (EscapeSize > 0) {
        // Skip back over the entire escaped newline sequence (backslash +
        // newline)
        Current -= (1 + EscapeSize);
      } else {
        break;
      }
    } else {
      break;
    }
  }
  return *Current;
}

[[nodiscard]] static bool isRawStringLiteral(const char *First,
                                             const char *Current) {
  assert(First <= Current);

  // Check if we can even back up.
  if (*Current != '"' || First == Current)
    return false;

  // Check for an "R".
  if (previousChar(First, Current) != 'R')
    return false;
  if (First == Current ||
      !isAsciiIdentifierContinue(previousChar(First, Current)))
    return true;

  // Check for a prefix of "u", "U", or "L".
  if (*Current == 'u' || *Current == 'U' || *Current == 'L')
    return First == Current ||
           !isAsciiIdentifierContinue(previousChar(First, Current));

  // Check for a prefix of "u8".
  if (*Current != '8' || First == Current ||
      previousChar(First, Current) != 'u')
    return false;
  return First == Current ||
         !isAsciiIdentifierContinue(previousChar(First, Current));
}

static void skipRawString(const char *&First, const char *const End) {
  assert(First[0] == '"');

  const char *Last = ++First;
  while (Last != End && *Last != '(')
    ++Last;
  if (Last == End) {
    First = Last; // Hit the end... just give up.
    return;
  }

  StringRef Terminator(First, Last - First);
  for (;;) {
    // Move First to just past the next ")".
    First = Last;
    while (First != End && *First != ')')
      ++First;
    if (First == End)
      return;
    ++First;

    // Look ahead for the terminator sequence.
    Last = First;
    while (Last != End && size_t(Last - First) < Terminator.size() &&
           Terminator[Last - First] == *Last)
      ++Last;

    // Check if we hit it (or the end of the file).
    if (Last == End) {
      First = Last;
      return;
    }
    if (size_t(Last - First) < Terminator.size())
      continue;
    if (*Last != '"')
      continue;
    First = Last + 1;
    return;
  }
}

// Returns the length of EOL, either 0 (no end-of-line), 1 (\n) or 2 (\r\n)
static unsigned isEOL(const char *First, const char *const End) {
  if (First == End)
    return 0;
  if (End - First > 1 && isVerticalWhitespace(First[0]) &&
      isVerticalWhitespace(First[1]) && First[0] != First[1])
    return 2;
  return !!isVerticalWhitespace(First[0]);
}

static void skipString(const char *&First, const char *const End) {
  assert(*First == '\'' || *First == '"' || *First == '<');
  const char Terminator = *First == '<' ? '>' : *First;
  for (++First; First != End && *First != Terminator; ++First) {
    // String and character literals don't extend past the end of the line.
    if (isVerticalWhitespace(*First))
      return;
    if (*First != '\\')
      continue;
    // Skip past backslash to the next character. This ensures that the
    // character right after it is skipped as well, which matters if it's
    // the terminator.
    if (++First == End)
      return;
    if (!isWhitespace(*First))
      continue;
    // Whitespace after the backslash might indicate a line continuation.
    const char *FirstAfterBackslashPastSpace = First;
    skipOverSpaces(FirstAfterBackslashPastSpace, End);
    if (unsigned NLSize = isEOL(FirstAfterBackslashPastSpace, End)) {
      // Advance the character pointer to the next line for the next
      // iteration.
      First = FirstAfterBackslashPastSpace + NLSize - 1;
    }
  }
  if (First != End)
    ++First; // Finish off the string.
}

// Returns the length of the skipped newline
static unsigned skipNewline(const char *&First, const char *End) {
  if (First == End)
    return 0;
  assert(isVerticalWhitespace(*First));
  unsigned Len = isEOL(First, End);
  assert(Len && "expected newline");
  First += Len;
  return Len;
}

static void skipToNewlineRaw(const char *&First, const char *const End) {
  for (;;) {
    if (First == End)
      return;

    unsigned Len = isEOL(First, End);
    if (Len)
      return;

    char LastNonWhitespace = ' ';
    do {
      if (!isHorizontalWhitespace(*First))
        LastNonWhitespace = *First;
      if (++First == End)
        return;
      Len = isEOL(First, End);
    } while (!Len);

    if (LastNonWhitespace != '\\')
      return;

    First += Len;
    // Keep skipping lines...
  }
}

static void skipLineComment(const char *&First, const char *const End) {
  assert(First[0] == '/' && First[1] == '/');
  First += 2;
  skipToNewlineRaw(First, End);
}

static void skipBlockComment(const char *&First, const char *const End) {
  assert(First[0] == '/' && First[1] == '*');
  if (End - First < 4) {
    First = End;
    return;
  }
  for (First += 3; First != End; ++First)
    if (First[-1] == '*' && First[0] == '/') {
      ++First;
      return;
    }
}

/// \returns True if the current single quotation mark character is a C++14
/// digit separator.
static bool isQuoteCppDigitSeparator(const char *const Start,
                                     const char *const Cur,
                                     const char *const End) {
  assert(*Cur == '\'' && "expected quotation character");
  // skipLine called in places where we don't expect a valid number
  // body before `start` on the same line, so always return false at the start.
  if (Start == Cur)
    return false;
  // The previous character must be a valid PP number character.
  // Make sure that the L, u, U, u8 prefixes don't get marked as a
  // separator though.
  char Prev = *(Cur - 1);
  if (Prev == 'L' || Prev == 'U' || Prev == 'u')
    return false;
  if (Prev == '8' && (Cur - 1 != Start) && *(Cur - 2) == 'u')
    return false;
  if (!isPreprocessingNumberBody(Prev))
    return false;
  // The next character should be a valid identifier body character.
  return (Cur + 1) < End && isAsciiIdentifierContinue(*(Cur + 1));
}

void Scanner::skipLine(const char *&First, const char *const End) {
  for (;;) {
    assert(First <= End);
    if (First == End)
      return;

    if (isVerticalWhitespace(*First)) {
      skipNewline(First, End);
      return;
    }
    const char *Start = First;
    // Use `LastNonWhitespace`to track if a line-continuation has ever been seen
    // before a new-line character:
    char LastNonWhitespace = ' ';
    while (First != End && !isVerticalWhitespace(*First)) {
      // Iterate over strings correctly to avoid comments and newlines.
      if (*First == '"' ||
          (*First == '\'' && !isQuoteCppDigitSeparator(Start, First, End))) {
        if (isRawStringLiteral(Start, First))
          skipRawString(First, End);
        else
          skipString(First, End);
        continue;
      }

      // Continue on the same line if an EOL is preceded with backslash
      if (First + 1 < End && *First == '\\') {
        if (unsigned Len = isEOL(First + 1, End)) {
          First += 1 + Len;
          continue;
        }
      }

      // Iterate over comments correctly.
      if (*First != '/' || End - First < 2) {
        if (!isWhitespace(*First))
          LastNonWhitespace = *First;
        ++First;
        continue;
      }

      if (First[1] == '/') {
        // "//...".
        skipLineComment(First, End);
        continue;
      }

      if (First[1] != '*') {
        if (!isWhitespace(*First))
          LastNonWhitespace = *First;
        ++First;
        continue;
      }

      // "/*...*/".
      skipBlockComment(First, End);
    }
    if (First == End)
      return;

    // Skip over the newline.
    skipNewline(First, End);

    if (LastNonWhitespace != '\\')
      break;
  }
}

static void skipWhitespace(const char *&First, const char *const End) {
  for (;;) {
    assert(First <= End);
    skipOverSpaces(First, End);

    if (End - First < 2)
      return;

    if (*First == '\\') {
      const char *Ptr = First + 1;
      while (Ptr < End && isHorizontalWhitespace(*Ptr))
        ++Ptr;
      if (Ptr != End && isVerticalWhitespace(*Ptr)) {
        skipNewline(Ptr, End);
        First = Ptr;
        continue;
      }
      return;
    }

    // Check for a non-comment character.
    if (First[0] != '/')
      return;

    // "// ...".
    if (First[1] == '/') {
      skipLineComment(First, End);
      return;
    }

    // Cannot be a comment.
    if (First[1] != '*')
      return;

    // "/*...*/".
    skipBlockComment(First, End);
  }
}

bool Scanner::lexModuleDirectiveBody(DirectiveKind Kind, const char *&First,
                                     const char *const End) {
  for (;;) {
    // Keep a copy of the First char incase it needs to be reset.
    const char *Previous = First;
    const dependency_directives_scan::Token &Tok = lexToken(First, End);
    if ((Tok.is(tok::hash) || Tok.is(tok::at)) &&
        (Tok.Flags & clang::Token::StartOfLine)) {
      CurDirToks.pop_back();
      First = Previous;
      return false;
    }
    if (Tok.isOneOf(tok::eof, tok::eod))
      return true;
    if (Tok.is(tok::semi))
      break;
  }

  lexPPDirectiveBody(First, End);
  pushDirective(Kind);
  return false;
}

dependency_directives_scan::Token &Scanner::lexToken(const char *&First,
                                                     const char *const End) {
  clang::Token Tok;
  TheLexer.LexFromRawLexer(Tok);
  First = Input.data() + TheLexer.getCurrentBufferOffset();
  assert(First <= End);

  unsigned Offset = TheLexer.getCurrentBufferOffset() - Tok.getLength();
  CurDirToks.emplace_back(Offset, Tok.getLength(), Tok.getKind(),
                          Tok.getFlags());
  return CurDirToks.back();
}

void Scanner::lexPPDirectiveBody(const char *&First, const char *const End) {
  while (true) {
    const dependency_directives_scan::Token &Tok = lexToken(First, End);
    if (Tok.is(tok::eod) || Tok.is(tok::eof))
      break;
  }
}

StringRef
Scanner::cleanStringIfNeeded(const dependency_directives_scan::Token &Tok) {
  bool NeedsCleaning = Tok.Flags & clang::Token::NeedsCleaning;
  if (LLVM_LIKELY(!NeedsCleaning))
    return Input.slice(Tok.Offset, Tok.getEnd());

  SmallString<64> Spelling;
  Spelling.resize(Tok.Length);

  // FIXME: C++11 raw string literals need special handling (see getSpellingSlow
  // in the Lexer). Currently we cannot see them due to our LangOpts.

  unsigned SpellingLength = 0;
  const char *BufPtr = Input.begin() + Tok.Offset;
  const char *AfterIdent = Input.begin() + Tok.getEnd();
  while (BufPtr < AfterIdent) {
    auto [Char, Size] = Lexer::getCharAndSizeNoWarn(BufPtr, LangOpts);
    Spelling[SpellingLength++] = Char;
    BufPtr += Size;
  }

  return SplitIds.try_emplace(StringRef(Spelling.begin(), SpellingLength), 0)
      .first->first();
}

std::optional<StringRef>
Scanner::tryLexIdentifierOrSkipLine(const char *&First, const char *const End) {
  const dependency_directives_scan::Token &Tok = lexToken(First, End);
  if (Tok.isNot(tok::raw_identifier)) {
    if (!Tok.is(tok::eod))
      skipLine(First, End);
    return std::nullopt;
  }

  return cleanStringIfNeeded(Tok);
}

StringRef Scanner::lexIdentifier(const char *&First, const char *const End) {
  std::optional<StringRef> Id = tryLexIdentifierOrSkipLine(First, End);
  assert(Id && "expected identifier token");
  return *Id;
}

bool Scanner::lexModule(const char *&First, const char *const End) {
  StringRef Id = lexIdentifier(First, End);
  bool Export = false;
  if (Id == "export") {
    Export = true;
    std::optional<StringRef> NextId = tryLexIdentifierOrSkipLine(First, End);
    if (!NextId)
      return false;
    Id = *NextId;
  }

  StringRef Module = "module";
  if (Id != Module && Id != "import") {
    skipLine(First, End);
    return false;
  }

  skipWhitespace(First, End);

  // Ignore this as a module directive if the next character can't be part of
  // an import.

  switch (*First) {
  case ':': {
    // `module :` is never the start of a valid module declaration.
    if (Id == Module) {
      skipLine(First, End);
      return false;
    }
    // A module partition starts with exactly one ':'. If we have '::', this is
    // a scope resolution instead and shouldn't be recognized as a directive
    // per P1857R3.
    if (First + 1 != End && First[1] == ':') {
      skipLine(First, End);
      return false;
    }
    // `import:(type)name` is a valid ObjC method decl, so check one more token.
    (void)lexToken(First, End);
    if (!tryLexIdentifierOrSkipLine(First, End))
      return false;
    break;
  }
  case ';': {
    // Handle the global module fragment `module;`.
    if (Id == Module && !Export)
      break;
    skipLine(First, End);
    return false;
  }
  case '<':
  case '"':
    break;
  default:
    if (!isAsciiIdentifierContinue(*First)) {
      skipLine(First, End);
      return false;
    }
  }

  TheLexer.seek(getOffsetAt(First), /*IsAtStartOfLine*/ false);

  DirectiveKind Kind;
  if (Id == Module)
    Kind = Export ? cxx_export_module_decl : cxx_module_decl;
  else
    Kind = Export ? cxx_export_import_decl : cxx_import_decl;

  return lexModuleDirectiveBody(Kind, First, End);
}

static inline bool isStartWithPreprocessedModuleDirective(const char *First,
                                                          const char *End) {
  assert(First <= End);
  if (*First == '_') {
    StringRef Str(First, End - First);
    return Str.starts_with(
               tok::getPPKeywordSpelling(tok::pp___preprocessed_module)) ||
           Str.starts_with(
               tok::getPPKeywordSpelling(tok::pp___preprocessed_import));
  }
  return false;
}

static void skipUntilMaybeCXX20ModuleDirective(const char *&First,
                                               const char *const End) {
  assert(First <= End);
  while (First != End) {
    if (*First == '#') {
      ++First;
      skipToNewlineRaw(First, End);
    }
    skipWhitespace(First, End);
    if (const auto Len = isEOL(First, End)) {
      First += Len;
      continue;
    }
    break;
  }
}

namespace {

static CXX20ModuleDirectiveKind
scanFirstCXX20ModuleDirective(StringRef Source) {
  const char *First = Source.begin();
  const char *const End = Source.end();
  skipUntilMaybeCXX20ModuleDirective(First, End);
  if (First == End)
    return CXX20ModuleDirectiveKind::None;

  // Check if the next token can even be a module directive before creating a
  // full lexer.
  if (!(*First == 'i' || *First == 'e' || *First == 'm'))
    return CXX20ModuleDirectiveKind::None;

  llvm::SmallVector<dependency_directives_scan::Token> Tokens;
  Scanner S(StringRef(First, End - First), Tokens);
  S.TheLexer.setParsingPreprocessorDirective(true);
  if (S.lexModule(First, End) || S.DirsWithToks.empty())
    return CXX20ModuleDirectiveKind::None;

  assert(S.DirsWithToks.size() == 1);
  const DirectiveWithTokens &Directive = S.DirsWithToks.front();
  switch (Directive.Kind) {
  case dependency_directives_scan::cxx_module_decl:
    assert(Directive.NumTokens >= 2);
    return Tokens[1].is(tok::semi)
               ? CXX20ModuleDirectiveKind::GlobalModuleFragment
               : CXX20ModuleDirectiveKind::NamedModuleDeclaration;
  case dependency_directives_scan::cxx_export_module_decl:
    return CXX20ModuleDirectiveKind::NamedModuleDeclaration;
  case dependency_directives_scan::cxx_import_decl:
  case dependency_directives_scan::cxx_export_import_decl:
    return CXX20ModuleDirectiveKind::ImportDeclaration;
  }
  llvm_unreachable("unexpected C++20 module directive kind");
}

} // namespace

ModuleUnitKind clang::scanInputForCXX20ModuleUnit(StringRef Source) {
  switch (scanFirstCXX20ModuleDirective(Source)) {
  case CXX20ModuleDirectiveKind::GlobalModuleFragment:
    return ModuleUnitKind::HasGlobalModuleFragment;
  case CXX20ModuleDirectiveKind::NamedModuleDeclaration:
    return ModuleUnitKind::NamedModuleWithoutGlobalModuleFragment;
  case CXX20ModuleDirectiveKind::None:
  case CXX20ModuleDirectiveKind::ImportDeclaration:
    return ModuleUnitKind::NotModuleUnit;
  }
  llvm_unreachable("unexpected C++20 module directive kind");
}

bool clang::isPreprocessedModuleFile(StringRef Source) {
  const char *First = Source.begin();
  const char *const End = Source.end();

  skipUntilMaybeCXX20ModuleDirective(First, End);
  if (First == End)
    return false;

  llvm::SmallVector<dependency_directives_scan::Token> Tokens;
  Scanner S(StringRef(First, End - First), Tokens);
  while (First != End) {
    if (*First == '#') {
      ++First;
      skipToNewlineRaw(First, End);
    } else if (*First == 'e') {
      S.TheLexer.seek(S.getOffsetAt(First), /*IsAtStartOfLine=*/true);
      StringRef Id = S.lexIdentifier(First, End);
      if (Id == "export") {
        std::optional<StringRef> NextId =
            S.tryLexIdentifierOrSkipLine(First, End);
        if (!NextId)
          return false;
        Id = *NextId;
      }
      if (Id == "__preprocessed_module" || Id == "__preprocessed_import")
        return true;
      skipToNewlineRaw(First, End);
    } else if (isStartWithPreprocessedModuleDirective(First, End))
      return true;
    else
      skipToNewlineRaw(First, End);

    skipWhitespace(First, End);
    if (const auto Len = isEOL(First, End)) {
      First += Len;
      continue;
    }
    break;
  }
  return false;
}
