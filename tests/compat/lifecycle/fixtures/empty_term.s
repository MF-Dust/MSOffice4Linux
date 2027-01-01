// Explicit zero-size __mod_term_func input section (0 rebase entries).
// Linked into a guest to produce a real size-0 S_MOD_TERM_FUNC_POINTERS table
// after run.sh sets the section type byte to 0xA.
.section __DATA,__mod_term_func
.p2align 3
