#include <JavaScriptCore/JavaScriptCore.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); } \
    else { printf("FAIL %s\n", msg); failures++; } \
} while (0)

static JSStringRef jsstr(const char *s)
{
    return JSStringCreateWithUTF8CString(s);
}

static int evaluate_number(JSGlobalContextRef ctx, const char *script, double *out)
{
    JSStringRef src = jsstr(script);
    JSValueRef exc = NULL;
    JSValueRef v = JSEvaluateScript(ctx, src, NULL, NULL, 0, &exc);
    JSStringRelease(src);
    if (v == NULL || exc != NULL) {
        if (exc != NULL) {
            JSValueRef e2 = NULL;
            JSStringRef s = JSValueToStringCopy(ctx, exc, &e2);
            if (s) {
                char buf[512];
                JSStringGetUTF8CString(s, buf, sizeof(buf));
                printf("INFO exception: %s\n", buf);
                JSStringRelease(s);
            }
        }
        return 0;
    }
    *out = JSValueToNumber(ctx, v, &exc);
    if (exc != NULL) return 0;
    return 1;
}

static void test_core(JSGlobalContextRef ctx)
{
    double n = 0;
    CHECK(evaluate_number(ctx, "1 + 2 === 3", &n) && n == 1.0, "1 + 2 === 3");
    CHECK(evaluate_number(ctx, "1 + 2", &n) && n == 3.0, "JSValueToNumber 1+2");

    /* JSON.parse + JSObjectGetProperty */
    JSStringRef src = jsstr("JSON.parse('{\"a\":42,\"b\":\"héllo\"}')");
    JSValueRef exc = NULL;
    JSValueRef v = JSEvaluateScript(ctx, src, NULL, NULL, 0, &exc);
    JSStringRelease(src);
    CHECK(v != NULL && exc == NULL && JSValueIsObject(ctx, v), "JSON.parse returns object");
    if (v && JSValueIsObject(ctx, v)) {
        JSObjectRef obj = JSValueToObject(ctx, v, &exc);
        JSStringRef ka = jsstr("a");
        JSValueRef a = JSObjectGetProperty(ctx, obj, ka, &exc);
        double av = JSValueToNumber(ctx, a, &exc);
        CHECK(exc == NULL && av == 42.0, "JSON.parse object property a == 42");
        JSStringRef kb = jsstr("b");
        JSValueRef b = JSObjectGetProperty(ctx, obj, kb, &exc);
        JSStringRef bs = JSValueToStringCopy(ctx, b, &exc);
        char buf[128];
        JSStringGetUTF8CString(bs, buf, sizeof(buf));
        CHECK(exc == NULL && strcmp(buf, "héllo") == 0, "JSON.parse property b == héllo");
        JSStringRelease(bs);
        JSStringRelease(ka);
        JSStringRelease(kb);
    }

    /* Function defined in a script, retrieved with JSObjectGetProperty and called. */
    JSStringRef fsrc = jsstr("function mul(x, y) { return x * y; } mul");
    JSValueRef fexc = NULL;
    JSValueRef fv = JSEvaluateScript(ctx, fsrc, NULL, NULL, 0, &fexc);
    JSStringRelease(fsrc);
    CHECK(fv != NULL && fexc == NULL && JSValueIsObject(ctx, fv), "JavaScript function value");
    if (fv && JSValueIsObject(ctx, fv)) {
        JSObjectRef fn = JSValueToObject(ctx, fv, &fexc);
        JSValueRef args[2] = { JSValueMakeNumber(ctx, 6), JSValueMakeNumber(ctx, 7) };
        JSValueRef result = JSObjectCallAsFunction(ctx, fn, NULL, 2, args, &fexc);
        double rv = JSValueToNumber(ctx, result, &fexc);
        CHECK(fexc == NULL && rv == 42.0, "JSObjectCallAsFunction 6*7 == 42");
    }

    /* Function call from a global property. */
    JSStringRef gsrc = jsstr("var add = function(a, b) { return a + b; }; add");
    JSValueRef gexc = NULL;
    JSValueRef gv = JSEvaluateScript(ctx, gsrc, NULL, NULL, 0, &gexc);
    JSStringRelease(gsrc);
    CHECK(gv != NULL && gexc == NULL && JSValueIsObject(ctx, gv), "global add function");
    if (gv && JSValueIsObject(ctx, gv)) {
        JSObjectRef global = JSContextGetGlobalObject(ctx);
        JSStringRef addKey = jsstr("add");
        JSValueRef addVal = JSObjectGetProperty(ctx, global, addKey, &gexc);
        CHECK(gexc == NULL && JSValueIsObject(ctx, addVal), "JSContextGetGlobalObject property add");
        JSObjectRef addFn = JSValueToObject(ctx, addVal, &gexc);
        JSValueRef args[2] = { JSValueMakeNumber(ctx, 20), JSValueMakeNumber(ctx, 22) };
        JSValueRef r = JSObjectCallAsFunction(ctx, addFn, global, 2, args, &gexc);
        double rv = JSValueToNumber(ctx, r, &gexc);
        CHECK(gexc == NULL && rv == 42.0, "global function add(20, 22) == 42");
        JSStringRelease(addKey);
    }

    /* Unicode string round trip. */
    const char *unicode_utf8 = "你好，世界 🌍 café";
    JSStringRef usrc = jsstr("'你好，世界 🌍 café'");
    JSValueRef uexc = NULL;
    JSValueRef uv = JSEvaluateScript(ctx, usrc, NULL, NULL, 0, &uexc);
    JSStringRelease(usrc);
    JSStringRef ustr = JSValueToStringCopy(ctx, uv, &uexc);
    size_t maxlen = JSStringGetMaximumUTF8CStringSize(ustr) + 1;
    char *ubuf = (char *)malloc(maxlen);
    size_t written = JSStringGetUTF8CString(ustr, ubuf, maxlen);
    CHECK(uexc == NULL && written > 0 && strcmp(ubuf, unicode_utf8) == 0, "Unicode string round trip");
    CHECK(JSStringGetLength(ustr) > 0, "Unicode JSStringGetLength");
    free(ubuf);
    JSStringRelease(ustr);

    /* JavaScript exceptions returned as objects. */
    JSStringRef esrc = jsstr("throw { code: 7, message: 'boom' };");
    JSValueRef eeexc = NULL;
    JSValueRef ev = JSEvaluateScript(ctx, esrc, NULL, NULL, 0, &eeexc);
    JSStringRelease(esrc);
    CHECK(eeexc != NULL && JSValueIsObject(ctx, eeexc), "exception object returned");
    if (eeexc != NULL && JSValueIsObject(ctx, eeexc)) {
        JSObjectRef eobj = JSValueToObject(ctx, eeexc, &eeexc);
        JSStringRef kcode = jsstr("code");
        JSValueRef code = JSObjectGetProperty(ctx, eobj, kcode, &eeexc);
        double cv = JSValueToNumber(ctx, code, &eeexc);
        CHECK(cv == 7.0, "exception object code == 7");
        JSStringRef kmsg = jsstr("message");
        JSValueRef msg = JSObjectGetProperty(ctx, eobj, kmsg, &eeexc);
        JSStringRef msgstr = JSValueToStringCopy(ctx, msg, &eeexc);
        char mbuf[64];
        JSStringGetUTF8CString(msgstr, mbuf, sizeof(mbuf));
        CHECK(strcmp(mbuf, "boom") == 0, "exception object message == boom");
        JSStringRelease(msgstr);
        JSStringRelease(kcode);
        JSStringRelease(kmsg);
    }

    /* Error object thrown by the engine. */
    JSStringRef esrc2 = jsstr("throw new Error('engine boom');");
    JSValueRef e2 = NULL;
    JSEvaluateScript(ctx, esrc2, NULL, NULL, 0, &e2);
    JSStringRelease(esrc2);
    CHECK(e2 != NULL && JSValueIsObject(ctx, e2), "Error exception object returned");
    if (e2 && JSValueIsObject(ctx, e2)) {
        JSObjectRef eobj = JSValueToObject(ctx, e2, &e2);
        JSStringRef kmsg = jsstr("message");
        JSValueRef msg = JSObjectGetProperty(ctx, eobj, kmsg, &e2);
        JSStringRef mstr = JSValueToStringCopy(ctx, msg, &e2);
        char mbuf[64];
        JSStringGetUTF8CString(mstr, mbuf, sizeof(mbuf));
        CHECK(strcmp(mbuf, "engine boom") == 0, "Error.message == engine boom");
        JSStringRelease(mstr);
        JSStringRelease(kmsg);
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    JSGlobalContextRef ctx = JSGlobalContextCreate(NULL);
    CHECK(ctx != NULL, "JSGlobalContextCreate");
    if (ctx == NULL)
        return 1;

    test_core(ctx);

    /* Release/recreate stability */
    JSGlobalContextRelease(ctx);
    int cycles_ok = 1;
    for (int i = 0; i < 20; i++) {
        JSGlobalContextRef c = JSGlobalContextCreate(NULL);
        if (!c) { cycles_ok = 0; break; }
        JSStringRef s = JSStringCreateWithUTF8CString("1+2 === 3");
        JSValueRef exc = NULL;
        JSValueRef v = JSEvaluateScript(c, s, NULL, NULL, 0, &exc);
        JSStringRelease(s);
        if (!v || exc || !JSValueToBoolean(c, v)) cycles_ok = 0;
        JSGlobalContextRelease(c);
        if (!cycles_ok) break;
    }
    CHECK(cycles_ok, "JSGlobalContext create/evaluate/release 20 cycles");

    printf("JSC_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
