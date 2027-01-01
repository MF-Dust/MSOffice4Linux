extern int leaf_fn(void);

int mid_fn(void)
{
    return leaf_fn() + 4;
}
