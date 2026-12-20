#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
int main(void){
  printf("uid=%d euid=%d HOME=%s\n", getuid(), geteuid(), getenv("HOME")?:"(null)");
  fflush(stdout);
  SecKeychainRef kc=NULL; OSStatus st=SecKeychainCopyDefault(&kc);
  printf("SecKeychainCopyDefault st=%d kc=%p\n",(int)st,(void*)kc);
  if(kc) CFRelease(kc);
  CFMutableDictionaryRef d=CFDictionaryCreateMutable(NULL,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
  CFDictionarySetValue(d,kSecClass,CFSTR("genp"));
  CFDictionarySetValue(d,kSecAttrService,CFSTR("m4probe"));
  CFDictionarySetValue(d,kSecAttrAccount,CFSTR("acct"));
  CFDictionarySetValue(d,kSecValueData,CFSTR("pw"));
  st=SecItemAdd(d,NULL); printf("SecItemAdd st=%d\n",(int)st);
  CFRelease(d);
  return 0;
}
