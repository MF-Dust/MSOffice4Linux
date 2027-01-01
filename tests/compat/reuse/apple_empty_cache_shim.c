/* Minimal linker-only symbol alias for `_objc_empty_cache` (absent in libobjc2 1.7).
 * Used ONLY in the second link attempt to observe runtime behavior past static linking.
 * It does not register classes, implement methods, or emulate ObjC behavior. */
void *_objc_empty_cache = 0;
