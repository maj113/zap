"""A generator of random C programs without undefined behaviour, for differential testing of compilers.

gen.py SEED > program.c

Each seed gives the same program. It has integer arithmetic in u32 and u64, with u8 and u16 storage; signed
comparisons and shifts on two's-complement casts; bounded double arithmetic; for loops with constant trip counts;
arrays indexed through masks; structs; switch; pointers within bounds; and calls through an acyclic call graph.
Every value ends up in a checksum, which dt_main() returns. The rules that keep it defined:
- arithmetic is done in u32 or u64 only: u8 and u16 values are widened first, so int promotion cannot overflow;
- shift counts are masked to the width; divisors are or-ed with 1; signed values are only compared or shifted;
- an index is masked to its array's power-of-two length; a pointer parameter points to at least 8 elements;
- doubles are clamped to (-1e9, 1e9) on every store; NaN and infinities clamp to a constant. Conversions to
  integers go through a range check;
- a call is a statement, never inside an expression, so evaluation order cannot change what it observes;
- loops have constant trip counts, and a loop body calls only functions that make no calls themselves.
"""
import random
import sys

U = ("u32", "u64")
STORE = ("u8", "u16", "u32", "u64")
MASK = {"u8": "0xffu", "u16": "0xffffu", "u32": "0xffffffffu", "u64": "0xffffffffffffffffull"}
WIDTH = {"u32": 32, "u64": 64}
INTERESTING = [0, 1, 2, 3, 7, 8, 15, 16, 31, 32, 63, 64, 127, 128, 255, 256, 0x7fff, 0x8000, 0xffff, 0x10000,
               0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, 0x7fffffffffffffff, 0x8000000000000000,
               0xffffffffffffffff, 0x5555555555555555, 0xaaaaaaaaaaaaaaaa, 0x123456789abcdef]


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.out = []
        self.indent = 1

    def chance(self, p):
        return self.r.random() < p

    def const(self, ty):
        v = self.r.choice(INTERESTING) if self.chance(0.6) else self.r.getrandbits(WIDTH.get(ty, 32))
        if ty in ("u8", "u16", "u32"):
            v &= {"u8": 0xff, "u16": 0xffff, "u32": 0xffffffff}[ty]
            return "%#xu" % v if v else "0u"
        return "%#xull" % (v & 0xffffffffffffffff) if v else "0ull"

    # The program's global state.
    def globals(self):
        self.gscalars = [("g%d" % i, self.r.choice(STORE)) for i in range(self.r.randint(3, 8))]
        self.gdoubles = ["d%d" % i for i in range(self.r.randint(1, 3))]
        self.arrays = [("a%d" % i, self.r.choice(STORE), 1 << self.r.randint(3, 6)) for i in range(self.r.randint(2, 4))]
        # u32 arrays of at least 8: pointer parameters point into them.
        self.arrays.append(("pa", "u32", 1 << self.r.randint(3, 5)))
        self.nstruct = 1 << self.r.randint(2, 4)
        lines = ["struct S {", "  u32 x;", "  u64 y;", "  u8 z[4];", "  double w;", "};"]
        for name, ty in self.gscalars:
            lines.append("static %s %s = %s;" % (ty, name, self.const(ty)))
        for name in self.gdoubles:
            lines.append("static double %s = %r;" % (name, self.r.choice([0.0, 1.0, 0.5, -2.25, 1e6, 3.75])))
        for name, ty, n in self.arrays:
            init = ", ".join(self.const(ty) for _ in range(min(n, 8)))
            lines.append("static %s %s[%d] = {%s};" % (ty, name, n, init))
        lines.append("static struct S s[%d] = {{%s, %s, {1, 2, 3, 4}, 1.5}};" %
                     (self.nstruct, self.const("u32"), self.const("u64")))
        lines.append("static u64 crc = 0xcbf29ce484222325ull;")
        lines += [
            "static u64 mix(u64 h, u64 v) { return (h ^ v) * 0x100000001b3ull; }",
            "static double clampd(double x) { return x > -1e9 && x < 1e9 ? x : 0.5; }",
            "static u32 d2u(double x) { return x >= 0.0 && x < 4294967295.0 ? (u32)x : 7u; }",
        ]
        return lines

    # Expressions: (text, type), side effect free.
    def leaf(self, ty, ctx):
        k = self.r.randint(0, 9)
        if k == 0:
            return self.const(ty)
        if k == 1 and ctx["ints"]:
            name, vty = self.r.choice(ctx["ints"])
            return "(%s)%s" % (ty, name)
        if k == 2:
            name, vty = self.r.choice(self.gscalars)
            return "(%s)%s" % (ty, name)
        if k == 3:
            name, aty, n = self.r.choice(self.arrays)
            return "(%s)%s[(%s) & %du]" % (ty, name, self.expr("u32", ctx, 1), n - 1)
        if k == 4:
            f = self.r.choice(("x", "y", "z[%d]" % self.r.randint(0, 3)))
            return "(%s)s[(%s) & %du].%s" % (ty, self.expr("u32", ctx, 1), self.nstruct - 1, f)
        if k == 5 and ctx["ptr"]:
            return "(%s)p[(%s) & 7u]" % (ty, self.expr("u32", ctx, 1))
        if k == 6 and ctx["loops"]:
            return "(%s)%s" % (ty, self.r.choice(ctx["loops"]))
        if k == 7:
            return "(%s)d2u(%s)" % (ty, self.dexpr(ctx, 1))
        if k == 8:
            return "(%s)%s" % (ty, self.r.choice(ctx["params"]))
        return self.const(ty)

    def expr(self, ty, ctx, depth):
        if depth <= 0 or self.chance(0.25):
            return self.leaf(ty, ctx)
        k = self.r.randint(0, 11)
        a = lambda: self.expr(ty, ctx, depth - 1)
        if k <= 3:
            return "(%s %s %s)" % (a(), self.r.choice(("+", "-", "*", "&", "|", "^")), a())
        if k == 4:
            return "(%s %s (%s & %du))" % (a(), self.r.choice(("<<", ">>")), a(), WIDTH[ty] - 1)
        if k == 5:
            return "(%s %s (%s | 1u))" % (a(), self.r.choice(("/", "%")), a())
        if k == 6:
            other = self.r.choice(U)
            return "(%s)(%s %s %s)" % (ty, self.expr(other, ctx, depth - 1),
                                       self.r.choice(("==", "!=", "<", ">", "<=", ">=")),
                                       self.expr(other, ctx, depth - 1))
        if k == 7:
            st = "i32" if self.chance(0.5) else "i64"
            src = "u32" if st == "i32" else "u64"
            if self.chance(0.5):
                return "(%s)((%s)%s %s (%s)%s)" % (ty, st, self.expr(src, ctx, depth - 1),
                                                   self.r.choice(("<", ">", "<=", ">=")), st,
                                                   self.expr(src, ctx, depth - 1))
            return "(%s)((%s)%s >> (%s & %du))" % (ty, st, self.expr(src, ctx, depth - 1),
                                                    self.expr("u32", ctx, depth - 1), WIDTH[src] - 1)
        if k == 8:
            return "(%s ? %s : %s)" % (self.expr("u32", ctx, depth - 1), a(), a())
        if k == 9:
            # ! yields an int: cast back, or a shift of it could overflow int.
            return "(%s)(%s%s)" % (ty, self.r.choice(("~", "-", "!")), a())
        if k == 10:
            other = "u64" if ty == "u32" else "u32"
            narrow = self.r.choice(("", "(u8)", "(u16)"))
            return "(%s)%s%s" % (ty, narrow, self.expr(other, ctx, depth - 1))
        # A rotate.
        w = WIDTH[ty]
        n = self.r.randint(1, w - 1)
        x = a()
        return "((%s << %d) | (%s >> %d))" % (x, n, x, w - n)

    def dexpr(self, ctx, depth):
        if depth <= 0 or self.chance(0.3):
            k = self.r.randint(0, 3)
            if k == 0:
                return self.r.choice(self.gdoubles)
            if k == 1 and ctx["dbls"]:
                return self.r.choice(ctx["dbls"])
            if k == 2:
                return "(double)%s" % self.expr("u32", ctx, 1)
            return "s[(%s) & %du].w" % (self.expr("u32", ctx, 1), self.nstruct - 1)
        k = self.r.randint(0, 3)
        if k <= 2:
            return "(%s %s %s)" % (self.dexpr(ctx, depth - 1), "+-*"[k], self.dexpr(ctx, depth - 1))
        return "(%s / (1.0 + (double)(%s & 255u)))" % (self.dexpr(ctx, depth - 1), self.expr("u32", ctx, 1))

    def cond(self, ctx):
        if self.chance(0.2):
            return "%s %s %s" % (self.dexpr(ctx, 1), self.r.choice(("<", ">")), self.dexpr(ctx, 1))
        ty = self.r.choice(U)
        return "%s %s %s" % (self.expr(ty, ctx, 2), self.r.choice(("==", "!=", "<", ">", "<=", ">=")),
                             self.expr(ty, ctx, 2))

    # Statements.
    def emit(self, line):
        self.out.append("  " * self.indent + line)

    def block(self, ctx, n, depth):
        for _ in range(n):
            self.stmt(ctx, depth)

    def stmt(self, ctx, depth):
        k = self.r.randint(0, 13)
        if k <= 2 and ctx["ints"]:
            name, ty = self.r.choice(ctx["ints"])
            op = self.r.choice(("=", "+=", "^=", "-=", "|=")) if ty in U else "="
            e = self.expr(ty if ty in U else "u32", ctx, 3)
            self.emit("%s %s %s;" % (name, op, e if ty in U else "(%s)%s" % (ty, e)))
        elif k == 3:
            name, ty = self.r.choice(self.gscalars)
            self.emit("%s = (%s)%s;" % (name, ty, self.expr("u64" if ty == "u64" else "u32", ctx, 3)))
        elif k == 4:
            name, ty, n = self.r.choice(self.arrays)
            self.emit("%s[(%s) & %du] = (%s)%s;" % (name, self.expr("u32", ctx, 2), n - 1, ty,
                                                   self.expr("u64" if ty == "u64" else "u32", ctx, 3)))
        elif k == 5:
            f = self.r.choice(("x", "y", "z[%d]" % self.r.randint(0, 3)))
            ty = {"x": "u32", "y": "u64"}.get(f, "u8")
            self.emit("s[(%s) & %du].%s = (%s)%s;" % (self.expr("u32", ctx, 2), self.nstruct - 1, f, ty,
                                                     self.expr("u64" if ty == "u64" else "u32", ctx, 3)))
        elif k == 6 and ctx["ptr"]:
            self.emit("p[(%s) & 7u] %s %s;" % (self.expr("u32", ctx, 2), self.r.choice(("=", "+=", "^=")),
                                               self.expr("u32", ctx, 3)))
        elif k == 7:
            target = self.r.choice(ctx["dbls"] + self.gdoubles)
            self.emit("%s = clampd(%s);" % (target, self.dexpr(ctx, 3)))
        elif k == 8 and depth > 0:
            self.emit("if (%s) {" % self.cond(ctx))
            self.indent += 1
            self.block(ctx, self.r.randint(1, 3), depth - 1)
            self.indent -= 1
            if self.chance(0.5):
                self.emit("} else {")
                self.indent += 1
                self.block(ctx, self.r.randint(1, 3), depth - 1)
                self.indent -= 1
            self.emit("}")
        elif k == 9 and depth > 0:
            self.emit("switch ((%s) & 7u) {" % self.expr("u32", ctx, 2))
            for case in sorted(self.r.sample(range(8), self.r.randint(1, 4))):
                self.emit("case %d:" % case)
                self.indent += 1
                self.block(ctx, self.r.randint(1, 2), depth - 1)
                if self.chance(0.8):
                    self.emit("break;")
                self.indent -= 1
            self.emit("default:")
            self.indent += 1
            self.block(ctx, 1, depth - 1)
            self.emit("break;")
            self.indent -= 1
            self.emit("}")
        elif k == 10 and depth > 0 and len(ctx["loops"]) < 2:
            var = "i%d" % len(ctx["loops"])
            self.emit("for (u32 %s = 0; %s < %du; %s++) {" % (var, var, self.r.randint(1, 8), var))
            self.indent += 1
            inner = dict(ctx, loops=ctx["loops"] + [var], in_loop=True)
            self.block(inner, self.r.randint(1, 4), depth - 1)
            self.indent -= 1
            self.emit("}")
        elif k == 11:
            callees = [f for f in self.funcs if f["index"] > ctx["index"] and (not ctx["in_loop"] or f["leaf"])]
            if callees and ctx["ints"]:
                f = self.r.choice(callees)
                ctx["state"]["calls"] = True
                name, ty = self.r.choice([v for v in ctx["ints"] if v[1] == "u64"] or ctx["ints"])
                self.emit("%s ^= (%s)%s(%s, %s, pa);" % (name, ty, f["name"], self.expr("u32", ctx, 2),
                                                        self.expr("u64", ctx, 2)))
            else:
                self.emit("crc = mix(crc, %s);" % self.expr("u64", ctx, 3))
        else:
            self.emit("crc = mix(crc, %s);" % self.expr("u64", ctx, 3))

    def function(self, index, count):
        name = "f%d" % index
        # Generated last-first, so the callees exist; the last functions make no calls.
        ctx = {"index": index, "ints": [], "dbls": [], "loops": [], "ptr": True, "in_loop": False,
               "params": ["a", "b"], "state": {"calls": False}}
        body_start = len(self.out)
        self.indent = 1
        for i in range(self.r.randint(2, 5)):
            ty = self.r.choice(STORE)
            v = "v%d" % i
            self.emit("%s %s = (%s)%s;" % (ty, v, ty, self.expr("u64" if ty == "u64" else "u32", ctx, 2)))
            ctx["ints"].append((v, ty))
        for i in range(self.r.randint(0, 2)):
            v = "w%d" % i
            self.emit("double %s = clampd(%s);" % (v, self.dexpr(ctx, 2)))
            ctx["dbls"].append(v)
        self.block(ctx, self.r.randint(3, 10), 3)
        ret = " ^ ".join("(u64)%s" % v for v, _ in ctx["ints"])
        self.emit("return mix(%s, (u64)d2u(%s));" % (ret, ctx["dbls"][0] if ctx["dbls"] else "1.0"))
        body = self.out[body_start:]
        del self.out[body_start:]
        func = {"name": name, "index": index, "leaf": not ctx["state"]["calls"],
                "text": ["static __attribute__((noinline)) u64 %s(u32 a, u64 b, u32 *p) {" % name] + body + ["}"]}
        return func

    def program(self):
        lines = ['#include "runtime.h"'] + self.globals()
        count = self.r.randint(2, 7)
        self.funcs = []
        for index in reversed(range(count)):
            self.funcs.append(self.function(index, count))
        for f in self.funcs:  # callees (higher indices) first
            lines += f["text"]
        lines.append("u64 dt_main(void) {")
        lines.append("  u64 h = f0(%s, %s, pa);" % (self.const("u32"), self.const("u64")))
        lines.append("  h = mix(h, crc);")
        for name, _ in self.gscalars:
            lines.append("  h = mix(h, (u64)%s);" % name)
        for name in self.gdoubles:
            lines.append("  h = mix(h, dt_bits(%s));" % name)
        for name, _, n in self.arrays:
            lines.append("  for (u32 i = 0; i < %du; i++) h = mix(h, (u64)%s[i]);" % (n, name))
        lines.append("  for (u32 i = 0; i < %du; i++) {" % self.nstruct)
        lines.append("    h = mix(h, s[i].x); h = mix(h, s[i].y); h = mix(h, dt_bits(s[i].w));")
        lines.append("    for (u32 j = 0; j < 4u; j++) h = mix(h, s[i].z[j]);")
        lines.append("  }")
        lines.append("  return h;")
        lines.append("}")
        return "\n".join(lines) + "\n"


if __name__ == "__main__":
    sys.stdout.write(Gen(int(sys.argv[1])).program())
