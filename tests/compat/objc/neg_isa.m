#include "base_a.h"

static unsigned long fake_isa_storage[4] = {0x1111111111111111UL, 0x2222222222222222UL, 0, 0};

int main(void) {
    // Object-like memory block whose first word (isa) points to non-class data
    // not registered as an ObjC class in any image.
    unsigned long fake_obj[8];
    memset(fake_obj, 0, sizeof(fake_obj));
    fake_obj[0] = (unsigned long)fake_isa_storage;
    id bad = (id)fake_obj;
    void *sel = sel_registerName("init");
    typedef void *(*MsgFn)(void *, void *);
    printf("before bogus isa dispatch\n");
    void *r = ((MsgFn)(void *)objc_msgSend)(bad, sel);
    printf("SHOULD_NOT_REACH %p\n", r);
    return 99;
}
