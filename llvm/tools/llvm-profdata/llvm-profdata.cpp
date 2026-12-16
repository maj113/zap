//===- llvm-profdata.cpp - LLVM profile data tool -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// llvm-profdata merge: merges instrumentation profiles (.profraw, .proftext,
// .profdata) into an indexed .profdata.
//
//   llvm-profdata merge [-o <file>|--output=<file>] [--sparse] <input>...
//
// An input is a file, a directory (its regular files, recursively) or - for
// standard input; @<file> reads further arguments from a response file.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/SmallSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ProfileData/InstrProfReader.h"
#include "llvm/ProfileData/InstrProfWriter.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Errc.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/ThreadPool.h"
#include "llvm/Support/Threading.h"
#include "llvm/Support/WithColor.h"
#include "llvm/Support/raw_ostream.h"
#include <algorithm>
#include <optional>

using namespace llvm;

static void warn(Twine Message, StringRef Whence = "") {
  WithColor::warning();
  if (!Whence.empty())
    errs() << Whence << ": ";
  errs() << Message << "\n";
}

static void warn(Error E) {
  if (E.isA<InstrProfError>()) {
    handleAllErrors(std::move(E),
                    [&](const InstrProfError &IPE) { warn(IPE.message()); });
  }
}

namespace {
class ProfdataError : public ErrorInfo<ProfdataError> {
public:
  static char ID;

  ProfdataError(Twine Message, Twine Whence = "")
      : Message(Message.str()), Whence(Whence.str()) {}

  void log(raw_ostream &OS) const override {
    if (!Whence.empty())
      OS << Whence << ": ";
    OS << Message;
  }

  void print() const {
    WithColor::error();
    log(errs());
    errs() << "\n";
  }

  std::error_code convertToErrorCode() const override {
    return inconvertibleErrorCode();
  }

private:
  std::string Message;
  std::string Whence;
};

char ProfdataError::ID = 0;
} // namespace

static Error makeError(Twine Message, StringRef Whence = "") {
  return make_error<ProfdataError>(Message, Whence);
}

static Error makeError(Error E, StringRef Whence = "") {
  return makeError(toString(std::move(E)), Whence);
}

static Error makeError(std::error_code EC, StringRef Whence = "") {
  return makeError(EC.message(), Whence);
}

static int reportError(Error E) {
  if (!E)
    return 0;
  handleAllErrors(
      std::move(E), [](const ProfdataError &PE) { PE.print(); },
      [](const ErrorInfoBase &EIB) {
        WithColor::error() << EIB.message() << "\n";
      });
  return 1;
}

static void handleMergeWriterError(Error E, StringRef WhenceFile,
                                   StringRef WhenceFunction, bool ShowHint) {
  if (!WhenceFile.empty())
    errs() << WhenceFile << ": ";
  if (!WhenceFunction.empty())
    errs() << WhenceFunction << ": ";

  auto IPE = instrprof_error::success;
  E = handleErrors(std::move(E),
                   [&IPE](std::unique_ptr<InstrProfError> E) -> Error {
                     IPE = E->get();
                     return Error(std::move(E));
                   });
  errs() << toString(std::move(E)) << "\n";

  if (ShowHint) {
    switch (IPE) {
    case instrprof_error::hash_mismatch:
    case instrprof_error::count_mismatch:
    case instrprof_error::value_site_count_mismatch:
      errs() << "Make sure that all profile data to be merged is generated "
                "from the same binary.\n";
      break;
    default:
      break;
    }
  }
}

namespace {
/// Keep track of merged data and reported errors.
struct WriterContext {
  InstrProfWriter Writer;
  SmallVector<std::pair<Error, std::string>, 0> Errors;
  std::mutex &ErrLock;
  SmallSet<instrprof_error, 4> &WriterErrorCodes;

  WriterContext(bool IsSparse, std::mutex &ErrLock,
                SmallSet<instrprof_error, 4> &WriterErrorCodes)
      : Writer(IsSparse, /*TemporalProfTraceReservoirSize=*/100,
               /*MaxTemporalProfTraceLength=*/10000,
               /*WritePrevVersion=*/false, /*RandomSeed=*/0),
        ErrLock(ErrLock), WriterErrorCodes(WriterErrorCodes) {}

  ~WriterContext() {
    for (auto &ErrorPair : Errors)
      consumeError(std::move(ErrorPair.first));
  }
};
} // namespace

/// Load an input into a writer context.
static Error loadInput(const std::string &Filename, WriterContext *WC) {
  // Only the first non-fatal error from InstrProfReader is kept.
  std::optional<std::pair<Error, std::string>> ReaderWarning;
  llvm::scope_exit ReaderWarningScope([&] {
    // If we hit a different error we may still have an error in ReaderWarning.
    // Consume it now to avoid an assert
    if (ReaderWarning)
      consumeError(std::move(ReaderWarning->first));
  });
  auto Warn = [&](Error E) {
    if (ReaderWarning) {
      consumeError(std::move(E));
      return;
    }
    // Only show the first time an error occurs in this file.
    auto [ErrCode, Msg] = InstrProfError::take(std::move(E));
    ReaderWarning = {make_error<InstrProfError>(ErrCode, Msg), Filename};
  };

  auto ReaderOrErr = InstrProfReader::create(Filename, Warn);
  if (Error E = ReaderOrErr.takeError()) {
    // Skip the empty profiles by returning silently.
    auto [ErrCode, Msg] = InstrProfError::take(std::move(E));
    if (ErrCode != instrprof_error::empty_raw_profile)
      WC->Errors.emplace_back(make_error<InstrProfError>(ErrCode, Msg),
                              Filename);
    return Error::success();
  }

  auto Reader = std::move(ReaderOrErr.get());
  if (Error E = WC->Writer.mergeProfileKind(Reader->getProfileKind())) {
    WC->Errors.emplace_back(std::move(E), Filename);
    return Error::success();
  }

  for (auto &I : *Reader) {
    const StringRef FuncName = I.Name;
    bool Reported = false;

    WC->Writer.addRecord(std::move(I), /*Weight=*/1, [&](Error E) {
      if (Reported) {
        consumeError(std::move(E));
        return;
      }
      Reported = true;
      // Only show hint the first time an error occurs.
      auto [ErrCode, Msg] = InstrProfError::take(std::move(E));
      std::unique_lock<std::mutex> ErrGuard{WC->ErrLock};
      bool FirstTime = WC->WriterErrorCodes.insert(ErrCode).second;
      handleMergeWriterError(make_error<InstrProfError>(ErrCode, Msg),
                             Filename, FuncName, FirstTime);
    });
  }

  if (Reader->hasTemporalProfile()) {
    auto &Traces = Reader->getTemporalProfTraces(/*Weight=*/1);
    if (!Traces.empty())
      WC->Writer.addTemporalProfileTraces(
          Traces, Reader->getTemporalProfTraceStreamSize());
  }
  if (Reader->hasError()) {
    if (Error E = Reader->getError()) {
      WC->Errors.emplace_back(std::move(E), Filename);
      return Error::success();
    }
  }

  std::vector<llvm::object::BuildID> BinaryIds;
  if (Error E = Reader->readBinaryIds(BinaryIds)) {
    WC->Errors.emplace_back(std::move(E), Filename);
    return Error::success();
  }
  WC->Writer.addBinaryIds(BinaryIds);

  if (ReaderWarning) {
    WC->Errors.emplace_back(std::move(ReaderWarning->first),
                            ReaderWarning->second);
  }
  return Error::success();
}

/// Load every \p Step th input from \p First into a writer context, in order.
static Error loadInputs(ArrayRef<std::string> Inputs, size_t First,
                        size_t Step, WriterContext *WC) {
  for (size_t I = First; I < Inputs.size(); I += Step)
    if (Error E = loadInput(Inputs[I], WC))
      return E;
  return Error::success();
}

/// Merge the \p Src writer context into \p Dst.
static Error mergeWriterContexts(WriterContext *Dst, WriterContext *Src) {
  for (auto &ErrorPair : Src->Errors)
    Dst->Errors.push_back(std::move(ErrorPair));
  Src->Errors.clear();

  if (Error E = Dst->Writer.mergeProfileKind(Src->Writer.getProfileKind()))
    return makeError(std::move(E));

  Dst->Writer.mergeRecordsFromWriter(std::move(Src->Writer), [&](Error E) {
    auto [ErrorCode, Msg] = InstrProfError::take(std::move(E));
    std::unique_lock<std::mutex> ErrGuard{Dst->ErrLock};
    bool FirstTime = Dst->WriterErrorCodes.insert(ErrorCode).second;
    if (FirstTime)
      warn(toString(make_error<InstrProfError>(ErrorCode, Msg)));
  });
  return Error::success();
}

static Error writeInstrProfile(StringRef OutputFilename,
                               InstrProfWriter &Writer) {
  std::error_code EC;
  raw_fd_ostream Output(OutputFilename.data(), EC, sys::fs::OF_None);
  if (EC)
    return makeError(EC, OutputFilename);
  if (Output.is_displayed())
    return makeError("cannot write a non-text format profile to the terminal");
  if (Error E = Writer.write(Output))
    warn(std::move(E));
  return Error::success();
}

static Error mergeInstrProfile(ArrayRef<std::string> Inputs,
                               StringRef OutputFilename, bool OutputSparse) {
  std::mutex ErrorLock;
  SmallSet<instrprof_error, 4> WriterErrorCodes;

  unsigned NumThreads = std::min(hardware_concurrency().compute_thread_count(),
                                 unsigned((Inputs.size() + 1) / 2));

  // Initialize the writer contexts.
  SmallVector<std::unique_ptr<WriterContext>, 4> Contexts;
  for (unsigned I = 0; I < NumThreads; ++I)
    Contexts.emplace_back(std::make_unique<WriterContext>(
        OutputSparse, ErrorLock, WriterErrorCodes));

  if (NumThreads == 1) {
    for (const std::string &Input : Inputs)
      if (Error E = loadInput(Input, Contexts[0].get()))
        return E;
  } else {
    Error FatalError = Error::success();
    auto hasFatalError = [&] {
      std::unique_lock<std::mutex> ErrGuard{ErrorLock};
      return static_cast<bool>(FatalError);
    };

    DefaultThreadPool Pool(hardware_concurrency(NumThreads));
    auto Async = [&](auto F, auto &&...Args) {
      Pool.async(
          [&, F](auto &&...InnerArgs) {
            if (hasFatalError())
              return;
            if (Error E = F(std::forward<decltype(InnerArgs)>(InnerArgs)...)) {
              std::unique_lock<std::mutex> ErrGuard{ErrorLock};
              if (FatalError)
                consumeError(std::move(E));
              else
                FatalError = std::move(E);
            }
          },
          std::forward<decltype(Args)>(Args)...);
    };

    // Load the inputs in parallel: context I loads inputs I, I + NumThreads...
    // in order, on a thread of its own, so no thread waits for a context
    // that another one holds, and each context adds its inputs in the same
    // order on every run.
    for (unsigned Ctx = 0; Ctx < NumThreads; ++Ctx)
      Async(loadInputs, Inputs, size_t(Ctx), size_t(NumThreads),
            Contexts[Ctx].get());
    Pool.wait();
    if (FatalError)
      return FatalError;

    // Merge the writer contexts together (~ lg(NumThreads) serial steps).
    unsigned Mid = Contexts.size() / 2;
    unsigned End = Contexts.size();
    assert(Mid > 0 && "Expected more than one context");
    do {
      for (unsigned I = 0; I < Mid; ++I)
        Async(mergeWriterContexts, Contexts[I].get(), Contexts[I + Mid].get());
      Pool.wait();
      if (FatalError)
        return FatalError;
      if (End & 1) {
        Async(mergeWriterContexts, Contexts[0].get(), Contexts[End - 1].get());
        Pool.wait();
        if (FatalError)
          return FatalError;
      }
      End = Mid;
      Mid /= 2;
    } while (Mid > 0);
  }

  // Report the deferred errors; any of them fails the merge.
  unsigned NumErrors = 0;
  for (std::unique_ptr<WriterContext> &WC : Contexts) {
    for (auto &ErrorPair : WC->Errors) {
      ++NumErrors;
      warn(toString(std::move(ErrorPair.first)), ErrorPair.second);
    }
  }
  if (NumErrors > 0)
    return makeError("no profile can be merged");

  return writeInstrProfile(OutputFilename, Contexts[0]->Writer);
}

static Error addInput(SmallVectorImpl<std::string> &Inputs,
                      StringRef Filename) {
  // If it's STDIN just pass it on.
  if (Filename == "-") {
    Inputs.emplace_back(Filename);
    return Error::success();
  }

  sys::fs::file_status Status;
  sys::fs::status(Filename, Status);
  if (!sys::fs::exists(Status))
    return makeError(make_error_code(errc::no_such_file_or_directory),
                     Filename);
  if (sys::fs::is_regular_file(Status)) {
    Inputs.emplace_back(Filename);
    return Error::success();
  }

  if (sys::fs::is_directory(Status)) {
    std::error_code EC;
    for (sys::fs::recursive_directory_iterator F(Filename, EC), E;
         F != E && !EC; F.increment(EC)) {
      if (sys::fs::is_regular_file(F->path()))
        if (Error E = addInput(Inputs, F->path()))
          return E;
    }
    if (EC)
      return makeError(EC, Filename);
  }
  return Error::success();
}

static constexpr const char *Usage =
    "usage: llvm-profdata merge [-o <file>|--output=<file>] [--sparse] "
    "<input>...";

// Parses the arguments after "merge" and merges.
static Error mergeMain(ArrayRef<const char *> Args) {
  std::string OutputFilename = "-";
  bool OutputSparse = false;
  SmallVector<std::string, 0> Inputs;
  for (size_t I = 0; I != Args.size(); ++I) {
    StringRef Arg = Args[I];
    if (Arg == "-" || !Arg.starts_with("-")) {
      if (Error E = addInput(Inputs, Arg))
        return E;
      continue;
    }
    StringRef Name = Arg.drop_front(Arg.starts_with("--") ? 2 : 1);
    auto [Key, Value] = Name.split('=');
    bool HasValue = Name.contains('=');
    if (Key == "o" || Key == "output") {
      if (!HasValue) {
        if (++I == Args.size())
          return makeError(Twine("missing value after ") + Arg);
        Value = Args[I];
      }
      OutputFilename = Value.str();
    } else if (Key == "sparse") {
      if (!HasValue || Value == "true" || Value == "1")
        OutputSparse = true;
      else if (Value == "false" || Value == "0")
        OutputSparse = false;
      else
        return makeError(Twine("invalid value for --sparse: ") + Value);
    } else if (Key == "instr" && !HasValue) {
      // Only instrumentation profiles exist; accepted for compatibility.
    } else {
      return makeError(Twine("unknown argument '") + Arg + "'", Usage);
    }
  }
  if (Inputs.empty())
    return makeError("no input files specified", Usage);
  return mergeInstrProfile(Inputs, OutputFilename, OutputSparse);
}

// The generated main (llvm-driver-template.cpp.in) runs InitLLVM around this
// and exits through Process::Exit.
int llvm_profdata_main(int argc, char **argv) {
  BumpPtrAllocator Alloc;
  SmallVector<const char *, 0> Args(argv + 1, argv + argc);
#ifdef _WIN32
  cl::ExpansionContext ECtx(Alloc, cl::TokenizeWindowsCommandLine);
#else
  cl::ExpansionContext ECtx(Alloc, cl::TokenizeGNUCommandLine);
#endif
  if (Error E = ECtx.expandResponseFiles(Args))
    return reportError(std::move(E));
  if (Args.empty() || StringRef(Args[0]) != "merge")
    return reportError(makeError("expected the merge command", Usage));
  return reportError(mergeMain(ArrayRef(Args).drop_front()));
}
