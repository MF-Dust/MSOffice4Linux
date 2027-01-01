int shared_state = 11;

int alpha_bump(void)
{
    shared_state += 1;
    return shared_state;
}

int alpha_peek(void)
{
    return shared_state;
}
