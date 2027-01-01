extern int diamond_value; // imported from libDiamondC.dylib

int *diamond_a_addr(void)
{
    return &diamond_value;
}

int diamond_a_write(int value)
{
    diamond_value = value;
    return diamond_value;
}
