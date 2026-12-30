/* pnd_kobj.h - Pinedra (local): the macros the object path's copy of the translated model kernel is compiled with
   (build/native/tr/kobj_gen.c, made by tools/10-port/kobj_take.py; pnd_kernel.c pnd_kobj_run): the translation's own
   (sh4_tr.h, the registers in locals), but for its calls. A call, a call through a register and a tail call go to
   the copied function of the target directly (kobj_call_at, kobj_jump: after go() as TR_GO has it, so that a native
   routine or host C at the target takes the call as before), and what is left of a call when the target ends somewhere
   else runs through the translation's or the interpreter's own loop until the program is back (kobj_until). Nothing
   else differs: the statements, the instruction count and the safe points are the translation's. */
#ifndef PND_KOBJ_H
#define PND_KOBJ_H
void kobj_call_at(u32 target, u32 ret);
void kobj_jump(u32 target);
#undef TR_ENTRY_CHECK
#define TR_ENTRY_CHECK(PC) ((void)0)
#undef TR_CALL
#define TR_CALL(T, F, RET, W) do { TR_STORE(W); sh4c.pc = (RET); kobj_call_at((T), (RET)); TR_LOAD; } while (0)
#undef TR_CALLD
#define TR_CALLD(T, RET, W) do { u32 t_ = (T); TR_STORE(W); sh4c.pc = (RET); kobj_call_at(t_, (RET)); TR_LOAD; } while (0)
#undef TR_BRA_OUT
#define TR_BRA_OUT(T, F, W) do { TR_STORE(W); sh4c.pc = (T); kobj_jump(T); return; } while (0)
#undef TR_DISPATCH_OUT
#define TR_DISPATCH_OUT do { return; } while (0)
#endif
