extern int diamond_value; // imported from libDiamondC.dylib

int *diamond_b_addr(void)
{
    return &diamond_value;
}

int diamond_b_read(void)
{
    return diamond_value;
}
