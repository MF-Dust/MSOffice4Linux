int shared_state = 101;

int beta_bump(void)
{
    shared_state += 1;
    return shared_state;
}

int beta_peek(void)
{
    return shared_state;
}
