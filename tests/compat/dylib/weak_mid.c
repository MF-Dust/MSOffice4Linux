extern int delta __attribute__((weak_import));
extern int leaf_fn(void);

int mid_fn(void)
{
    // A missing weak library must leave the next strong library's ordinal intact.
    if (&delta != 0)
        return -1;
    return leaf_fn() + 4;
}
