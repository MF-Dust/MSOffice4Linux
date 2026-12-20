#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static volatile int g_stop=0; static int g_fd=-1, g_port=0, g_mode=0;
static void send_bin(int cfd, const char *ct, const char *cc, const char *b) {
    char h[512]; int n=snprintf(h,sizeof(h),"HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: %s\r\nConnection: close\r\n\r\n",ct,strlen(b),cc);
    write(cfd,h,n); write(cfd,b,strlen(b));
}
static void *srv(void *a){(void)a;while(!g_stop){struct sockaddr_in ca;socklen_t cl=sizeof(ca);int c=accept(g_fd,(struct sockaddr*)&ca,&cl);if(c<0)continue;char buf[1024];ssize_t n=read(c,buf,1023);if(n<=0){close(c);continue;}buf[n]=0;
if(strncmp(buf,"GET /page ",10)==0) send_bin(c,"text/html","no-store","<html><head><link rel='icon' href='data:,'></head><body><img src='/a.svg'><script>var x=new XMLHttpRequest();x.open('GET','/async',true);x.send(null);</script></body></html>");
else if(strncmp(buf,"GET /a.svg ",11)==0) send_bin(c,"image/svg+xml",(g_mode==1||g_mode==3)?"public,max-age=3600":"no-store","<svg xmlns='http://www.w3.org/2000/svg' width='48' height='48'><circle cx='24' cy='24' r='22' fill='#0067b8'/></svg>");
else send_bin(c,"text/plain",(g_mode==2||g_mode==3)?"public,max-age=3600":"no-store","ASYNC_OK");
close(c);}return NULL;}
int main(int argc,char**argv){g_mode=argc>1?atoi(argv[1]):0;@autoreleasepool{[NSApplication sharedApplication];
g_fd=socket(AF_INET,SOCK_STREAM,0);int y=1;setsockopt(g_fd,SOL_SOCKET,SO_REUSEADDR,&y,sizeof(y));
struct sockaddr_in a={};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
bind(g_fd,(struct sockaddr*)&a,sizeof(a));listen(g_fd,16);socklen_t al=sizeof(a);getsockname(g_fd,(struct sockaddr*)&a,&al);g_port=ntohs(a.sin_port);
pthread_t t;pthread_create(&t,NULL,srv,NULL);
NSWindow *win=[[NSWindow alloc] initWithContentRect:NSMakeRect(40,40,320,240) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];
WebView *wv=[[WebView alloc] initWithFrame:NSMakeRect(0,0,320,240)];
[win setContentView:wv];[win makeKeyAndOrderFront:nil];
[[wv mainFrame] loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:[NSString stringWithFormat:@"http://127.0.0.1:%d/page",g_port]]]];
[[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.5]];
[win release];[wv release];
g_stop=1;int w=socket(AF_INET,SOCK_STREAM,0);connect(w,(struct sockaddr*)&a,sizeof(a));close(w);close(g_fd);pthread_join(t,NULL);}return 0;}
#pragma clang diagnostic pop
