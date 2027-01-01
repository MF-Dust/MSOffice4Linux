#pragma once
#include <darwin_constants.h>
extern int *__error(void);
#define errno (*__error())
