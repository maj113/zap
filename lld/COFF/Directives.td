include "llvm/Option/OptParser.td"

// The linker directives that compilers and #pragma comment(linker, ...) put in
// an object's .drectve section. They keep link.exe's spelling: a slash or a
// dash, the name in any case, and a value after a colon. lld-link's command
// line is lld/Common/Options.td.

class F<string name> : Flag<["/", "-", "/?", "-?"], name>;
class P<string name> : Joined<["/", "-", "/?", "-?"], name#":">;

def aligncomm : P<"aligncomm">;
def alternatename : P<"alternatename">;
def arm64xsameaddress : P<"arm64xsameaddress">;
def defaultlib : P<"defaultlib">;
def entry : P<"entry">;
def export : P<"export">;
def failifmismatch : P<"failifmismatch">;
def incl : P<"include">;
def manifestdependency : P<"manifestdependency">;
def merge : P<"merge">;
def nodefaultlib : P<"nodefaultlib">;
def disallowlib : P<"disallowlib">, Alias<nodefaultlib>;
def release : F<"release">;
def section : P<"section">;
def stack : P<"stack">;
def subsystem : P<"subsystem">;

// Accepted and ignored, as link.exe does.
def editandcontinue : F<"editandcontinue">;
def guardsym : P<"guardsym">;
def throwingnew : F<"throwingnew">;
def inferasanlibs : F<"inferasanlibs">;
def inferasanlibs_no : F<"inferasanlibs:no">;
