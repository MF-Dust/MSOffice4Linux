// Local CFNotificationCenter registration/filtering/snapshot removal/sync delivery.
#include "t_common.h"

#define MAX_LOG 128
static CFNotificationCenterRef log_center[MAX_LOG];
static void *log_obs[MAX_LOG];
static CFStringRef log_name[MAX_LOG];
static const void *log_obj[MAX_LOG];
static CFDictionaryRef log_ui[MAX_LOG];
static pthread_t log_tid[MAX_LOG];
static int log_n = 0;

static CFStringRef k_key, v_val;
static CFStringRef n1, n2;
static CFNotificationCenterRef center_g;
static int obj_a_global = 123;
static const void *tok_rm, *tok_b2;
static int rm_calls = 0;

static void rec_cb(CFNotificationCenterRef center, void *observer, CFNotificationName name,
                   const void *object, CFDictionaryRef userInfo) {
    if (log_n < MAX_LOG) {
        log_center[log_n] = center;
        log_obs[log_n] = observer;
        log_name[log_n] = name;
        log_obj[log_n] = object;
        log_ui[log_n] = userInfo;
        log_tid[log_n] = pthread_self();
        log_n++;
    }
}

static int count_obs(const void *token) {
    int c = 0;
    for (int i = 0; i < log_n; ++i)
        if (log_obs[i] == token) c++;
    return c;
}

static void rm_cb(CFNotificationCenterRef center, void *observer, CFNotificationName name,
                  const void *object, CFDictionaryRef userInfo) {
    (void)object; (void)userInfo;
    rec_cb(center, observer, name, object, userInfo);
    rm_calls++;
    // Remove both another observer that has not run yet in this snapshot AND ourselves.
    CFNotificationCenterRemoveObserver(center, tok_b2, NULL, NULL);
    CFNotificationCenterRemoveEveryObserver(center, tok_rm);
}

static void *post_worker(void *arg) {
    CFNotificationCenterRef c = (CFNotificationCenterRef)arg;
    if (CFNotificationCenterGetLocalCenter() != c)
        return (void *)(intptr_t)9;
    CFNotificationCenterPostNotification(c, n1, &obj_a_global, NULL, 1);
    return NULL;
}

static int obj_a = 1, obj_b = 2;

int main(void) {
    center_g = CFNotificationCenterGetLocalCenter();
    T_CHECK(center_g != NULL && center_g == CFNotificationCenterGetLocalCenter(), 1);
    T_CHECK(CFGetTypeID(center_g) == CFNotificationCenterGetTypeID(), 2);

    n1 = CFStringCreateWithCString(NULL, "cfrl.note.one", kCFStringEncodingUTF8);
    n2 = CFStringCreateWithCString(NULL, "cfrl.note.two", kCFStringEncodingUTF8);
    k_key = CFStringCreateWithCString(NULL, "k", kCFStringEncodingUTF8);
    v_val = CFStringCreateWithCString(NULL, "v123", kCFStringEncodingUTF8);
    T_CHECK(n1 && n2 && k_key && v_val, 3);
    const void *keys[1] = {k_key};
    const void *vals[1] = {v_val};
    CFDictionaryRef ui = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks,
                                            &kCFTypeDictionaryValueCallBacks);
    T_CHECK(ui != NULL, 4);

    // 1. Name filter (NULL = any), argument passthrough, registration FIFO order,
    //    and suspensionBehavior Drop(1)/DeliverImmediately(4) both deliver locally.
    int t1 = 1, t2 = 2, t3 = 3;
    CFNotificationCenterAddObserver(center_g, &t1, rec_cb, n1, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    CFNotificationCenterAddObserver(center_g, &t2, rec_cb, n2, NULL, CFNotificationSuspensionBehaviorDrop);
    CFNotificationCenterAddObserver(center_g, &t3, rec_cb, NULL, NULL, CFNotificationSuspensionBehaviorDrop);

    CFNotificationCenterPostNotification(center_g, n1, &obj_a, ui, 0);
    T_CHECK(log_n == 2, 5);
    T_CHECK(log_obs[0] == &t1 && log_obs[1] == &t3, 6); // FIFO registration order
    for (int i = 0; i < 2; ++i) {
        T_CHECK(log_center[i] == center_g, 7);
        T_CHECK(log_name[i] == n1 && log_obj[i] == &obj_a && log_ui[i] == ui, 8);
    }
    T_CHECK(CFDictionaryGetValue(ui, k_key) == v_val, 9);
    T_CHECK(CFDictionaryGetValue(ui, k_key) == v_val, 10);

    // Post n2: matches t2 and wildcard t3 (now log indices 2,3 in FIFO order).
    CFNotificationCenterPostNotification(center_g, n2, &obj_b, ui, 1);
    T_CHECK(log_n == 4 && log_obs[2] == &t2 && log_obs[3] == &t3, 11);

    // 2. Object filter: registration object non-NULL matches only identical object pointer.
    int t4 = 4;
    CFNotificationCenterAddObserver(center_g, &t4, rec_cb, n1, &obj_a, CFNotificationSuspensionBehaviorDeliverImmediately);
    CFNotificationCenterPostNotification(center_g, n1, &obj_a, ui, 0); // matches t1,t3,t4
    int d_count_after_match = count_obs(&t4);
    T_CHECK(d_count_after_match == 1, 12);
    CFNotificationCenterPostNotification(center_g, n1, &obj_b, ui, 0); // t4 filtered out
    T_CHECK(count_obs(&t4) == 1, 13);
    CFNotificationCenterRemoveObserver(center_g, &t4, n1, &obj_a);
    CFNotificationCenterPostNotification(center_g, n1, &obj_a, ui, 0);
    T_CHECK(count_obs(&t4) == 1, 14);

    // RemoveObserver with non-matching name does not remove; NULL name removes all names.
    CFNotificationCenterRemoveObserver(center_g, &t2, n1, NULL);
    CFNotificationCenterPostNotification(center_g, n2, NULL, NULL, 0); // t2 and t3 still active
    T_CHECK(count_obs(&t2) == 2, 15);
    CFNotificationCenterRemoveObserver(center_g, &t2, NULL, NULL);
    CFNotificationCenterPostNotification(center_g, n2, NULL, NULL, 0); // only t3 wildcard
    T_CHECK(count_obs(&t2) == 2, 16);

    // 3. Callback removes subsequent observer and itself: no deadlock, removed item skipped.
    int ta = 10, tb = 11, tc = 12;
    tok_rm = &ta;
    tok_b2 = &tb;
    CFNotificationCenterAddObserver(center_g, &ta, rm_cb, n2, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    CFNotificationCenterAddObserver(center_g, &tb, rec_cb, n2, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    CFNotificationCenterAddObserver(center_g, &tc, rec_cb, n2, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    // Current active n2 observers before post: t3 (wildcard), ta, tb, tc (t1 is n1-only).
    int tc_before = count_obs(&tc);
    int tb_before = count_obs(&tb);
    CFNotificationCenterPostNotification(center_g, n2, NULL, NULL, 0);
    T_CHECK(rm_calls == 1, 17);
    T_CHECK(count_obs(&ta) == 1 && count_obs(&tb) == tb_before && count_obs(&tc) == tc_before + 1, 18);
    CFNotificationCenterPostNotification(center_g, n2, NULL, NULL, 0);
    T_CHECK(rm_calls == 1 && count_obs(&tc) == tc_before + 2, 19);
    CFNotificationCenterRemoveEveryObserver(center_g, &tc);

    // 4. RemoveEveryObserver clears all name registrations for that observer.
    int te = 20;
    CFNotificationCenterAddObserver(center_g, &te, rec_cb, n1, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    CFNotificationCenterAddObserver(center_g, &te, rec_cb, n2, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
    CFNotificationCenterRemoveEveryObserver(center_g, &te);
    CFNotificationCenterRemoveEveryObserver(center_g, &te); // idempotent
    CFNotificationCenterPostNotification(center_g, n1, NULL, NULL, 0);
    CFNotificationCenterPostNotification(center_g, n2, NULL, NULL, 0);
    T_CHECK(count_obs(&te) == 0, 20);

    // 5. Background thread synchronous Post: callback runs on posting thread.
    // Post from worker with object==&val_v (distinct from earlier posts) to isolate entry.
    pthread_t wt;
    T_CHECK(pthread_create(&wt, NULL, post_worker, center_g) == 0, 21);
    void *pret = NULL;
    T_CHECK(pthread_join(wt, &pret) == 0, 22);
    T_CHECK(pret == NULL, 23);
    // Find entries with object==&obj_a_global and name==n1 from the worker post.
    // and t1 (name n1, object NULL). Verify both ran on worker thread.
    int found_worker_entries = 0;
    for (int i = 0; i < log_n; ++i) {
        if (log_obj[i] == &obj_a_global && log_name[i] == n1) {
            T_CHECK(log_center[i] == center_g, 24);
            T_CHECK(!pthread_equal(log_tid[i], pthread_self()), 25); // ran on worker, not main
            found_worker_entries++;
        }
    }
    T_CHECK(found_worker_entries >= 2, 26);

    CFNotificationCenterRemoveEveryObserver(center_g, &t1);
    CFNotificationCenterRemoveEveryObserver(center_g, &t3);
    CFRelease(ui);
    CFRelease(n1);
    CFRelease(n2);
    CFRelease(k_key);
    CFRelease(v_val);
    printf("NOTIFY_LOCAL_OK\n");
    return 0;
}
