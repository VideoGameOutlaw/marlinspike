/* Opcodes. Code is an array of int32: the opcode, then its operands.
   Operand kinds: r register, k constant index, i immediate, j jump target,
   p child prototype index, c inline cache index. */
#ifndef MS_BYTECODE_H
#define MS_BYTECODE_H

#define OPCODES(X)                       \
    X(NOP, "")                           \
    X(LOADK, "rk")                       \
    X(LOADI, "ri")                       \
    X(LOADU, "r")                        \
    X(LOADNULL, "r")                     \
    X(LOADTRUE, "r")                     \
    X(LOADFALSE, "r")                    \
    X(LOADHOLE, "r")                     \
    X(MOV, "rr")                         \
    X(CHECKTDZ, "rk")                    \
    X(CHECKTHIS, "r")                    \
    X(NEWCELL, "ri")                     \
    X(GETCELL, "rr")                     \
    X(SETCELL, "rr")                     \
    X(GETUP, "ri")                       \
    X(SETUP, "ir")                       \
    X(GETGLOBAL, "rkc")                  \
    X(TYPEOFGLOBAL, "rk")                \
    X(SETGLOBAL, "krc")                  \
    X(DEFGLOBAL, "kri")                  \
    X(DEFLEX, "kri")                      \
    X(INITLEX, "kr")                     \
    X(GETPROP, "rrkc")                   \
    X(SETPROP, "rkrc")                   \
    X(GETELEM, "rrr")                    \
    X(SETELEM, "rrr")                    \
    X(DELPROP, "rrr")                    \
    X(GETSUPER, "rrr")                    \
    X(IN, "rrr")                         \
    X(INSTANCEOF, "rrr")                 \
    X(ADD, "rrr")                        \
    X(SUB, "rrr")                        \
    X(MUL, "rrr")                        \
    X(DIV, "rrr")                        \
    X(MOD, "rrr")                        \
    X(EXP, "rrr")                        \
    X(BAND, "rrr")                       \
    X(BOR, "rrr")                        \
    X(BXOR, "rrr")                       \
    X(SHL, "rrr")                        \
    X(SHR, "rrr")                        \
    X(USHR, "rrr")                       \
    X(EQ, "rrr")                         \
    X(NE, "rrr")                         \
    X(SEQ, "rrr")                        \
    X(SNE, "rrr")                        \
    X(LT, "rrr")                         \
    X(LE, "rrr")                         \
    X(GT, "rrr")                         \
    X(GE, "rrr")                         \
    X(NEG, "rr")                         \
    X(POS, "rr")                         \
    X(NOT, "rr")                         \
    X(BNOT, "rr")                        \
    X(TYPEOF, "rr")                      \
    X(INC, "rr")                         \
    X(DEC, "rr")                         \
    X(TOSTR, "rr")                       \
    X(JMP, "j")                          \
    X(JT, "rj")                          \
    X(JF, "rj")                          \
    X(JNULLISH, "rj")                    \
    X(JEQI, "rij")                       \
    X(CALL, "rrrrik")                    \
    X(CALLV, "rrrrk")                    \
    X(NEW, "rrrik")                      \
    X(NEWV, "rrrk")                      \
    X(SUPERCALL, "rri")                  \
    X(SUPERCALLV, "rr")                  \
    X(RET, "r")                          \
    X(RETU, "")                          \
    X(CLOSURE, "rp")                     \
    X(NEWOBJ, "r")                       \
    X(NEWARR, "r")                       \
    X(APUSH, "rr")                       \
    X(ASPREAD, "rr")                     \
    X(AHOLE, "r")                        \
    X(DEFFIELD, "rrr")                   \
    X(DEFMETHOD, "rrri")                 \
    X(DEFGET, "rrri")                    \
    X(DEFSET, "rrri")                    \
    X(COPYPROPS, "rr")                   \
    X(OBJREST, "rrr")                    \
    X(CLASS, "rrri")                     \
    X(THROW, "r")                        \
    X(THROWERR, "ik")                    \
    X(TRY, "rij")                        \
    X(ENDTRY, "i")                       \
    X(GETITER, "rr")                     \
    X(ITERNEXT, "rrj")                   \
    X(ITERCLOSE, "r")                    \
    X(ITERSTEP, "rr")                    \
    X(ITERREST, "rr")                    \
    X(FORIN, "rr")                       \
    X(YIELD, "rr")                       \
    X(AWAIT, "rr")                       \
    X(REST, "ri")                        \
    X(ARGS, "r")                         \
    X(CALLEE, "r")

enum {
#define X(n, s) OP_##n,
    OPCODES(X)
#undef X
        OP__COUNT
};

extern const char *const op_names[];
extern const char *const op_operands[];

#endif
