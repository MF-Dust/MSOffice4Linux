// Mach-O guest tests for /usr/lib/libsqlite3.dylib bindings.
#include "min_libc.h"
#include "min_sqlite3.h"

// Note on memory ownership:
// - sqlite3_malloc*/sqlite3_mprintf results are released ONLY via sqlite3_free.
// - sqlite3_column_text*/sqlite3_errmsg* return borrowed pointers and are never freed.
// - sqlite3_exec errmsg out-param is allocated with sqlite3_malloc and must use sqlite3_free.

static int exec_ok(sqlite3 *db, const char *sql) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &errmsg);
    if (errmsg) sqlite3_free(errmsg);
    return rc == SQLITE_OK;
}

static int count_rows(sqlite3 *db, const char *sql) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    int n = 0;
    while (sqlite3_step(st) == SQLITE_ROW) ++n;
    sqlite3_finalize(st);
    return n;
}

static int test_memory_tx(const char *tmp) {
    (void)tmp;
    sqlite3 *db = NULL;
    if (sqlite3_open(":memory:", &db) != SQLITE_OK || !db) return 11;
    if (sqlite3_busy_timeout(db, 2500) != SQLITE_OK) return 12;
    if (!exec_ok(db, "CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT UNIQUE, big INTEGER, ratio REAL, data BLOB, extra TEXT)")) return 13;

    if (!exec_ok(db, "BEGIN")) return 14;
    if (sqlite3_get_autocommit(db) != 0) return 15;

    sqlite3_stmt *ins = NULL;
    if (sqlite3_prepare_v2(db, "INSERT INTO t(id, name, big, ratio, data, extra) VALUES(:id, :name, :big, :ratio, :data, :extra)", -1, &ins, NULL) != SQLITE_OK) return 16;
    if (sqlite3_bind_parameter_count(ins) != 6) return 17;
    if (!cl_streq(sqlite3_bind_parameter_name(ins, 2), ":name")) return 18;
    if (sqlite3_bind_parameter_index(ins, ":big") != 3) return 19;

    const char *names[5] = {"中文甲", "中文乙", "静态丙", "中文丁_四", "中文戊_五"};
    long long bigs[5] = {1000000000001LL, -50000000002LL, 42LL, 9007199254740991LL, -1LL};
    unsigned char blob[5] = {0x00, 0xFF, 0x7F, 0x01, 0x80};
    for (int i = 0; i < 5; ++i) {
        if (sqlite3_bind_int(ins, 1, i + 1) != SQLITE_OK) return 20;
        if (i == 0) {
            // SQLITE_TRANSIENT: source buffer is overwritten right after binding.
            char stackcopy[64];
            unsigned long nl = cl_strlen(names[i]);
            memcpy(stackcopy, names[i], nl + 1);
            if (sqlite3_bind_text(ins, 2, stackcopy, -1, SQLITE_TRANSIENT) != SQLITE_OK) return 21;
            memset(stackcopy, 'X', nl); // must NOT affect bound value
        } else if (i == 2) {
            // SQLITE_STATIC: immutable literal kept alive by static storage.
            static const char static_name[] = "静态丙";
            if (sqlite3_bind_text(ins, 2, static_name, (int)sizeof(static_name) - 1, SQLITE_STATIC) != SQLITE_OK) return 22;
        } else {
            if (sqlite3_bind_text(ins, 2, names[i], -1, SQLITE_TRANSIENT) != SQLITE_OK) return 23;
        }
        if (sqlite3_bind_int64(ins, 3, bigs[i]) != SQLITE_OK) return 24;
        if (sqlite3_bind_double(ins, 4, (double)(i + 1) * 1.25 + 0.5) != SQLITE_OK) return 25;
        if (sqlite3_bind_blob(ins, 5, blob, 5, SQLITE_STATIC) != SQLITE_OK) return 26;
        if (i == 0) {
            if (sqlite3_bind_null(ins, 6) != SQLITE_OK) return 27;
        } else {
            if (sqlite3_bind_text(ins, 6, "extra-文本", -1, SQLITE_TRANSIENT) != SQLITE_OK) return 28;
        }
        if (sqlite3_step(ins) != SQLITE_DONE) return 29;
        if (sqlite3_last_insert_rowid(db) != i + 1) return 30;
        if (sqlite3_changes(db) != 1) return 31;
        if (i < 4) {
            if (sqlite3_reset(ins) != SQLITE_OK || sqlite3_clear_bindings(ins) != SQLITE_OK) return 32;
        }
    }
    if (sqlite3_finalize(ins) != SQLITE_OK) return 33;

    if (!exec_ok(db, "COMMIT")) return 34;
    if (sqlite3_get_autocommit(db) != 1) return 35;
    if (sqlite3_total_changes(db) < 5) return 36;

    // Rollback path: modify and delete inside a transaction, then roll back.
    if (!exec_ok(db, "BEGIN")) return 37;
    if (!exec_ok(db, "UPDATE t SET name='未提交改名' WHERE id=2")) return 38;
    if (!exec_ok(db, "DELETE FROM t WHERE id=4")) return 39;
    if (count_rows(db, "SELECT * FROM t") != 4) return 40;
    if (!exec_ok(db, "ROLLBACK")) return 41;
    if (sqlite3_get_autocommit(db) != 1) return 42;
    if (count_rows(db, "SELECT * FROM t") != 5) return 43;

    // Exact row-by-row verification with column_* accessors.
    sqlite3_stmt *sel = NULL;
    const char *q = "SELECT id, name, big, ratio, data, extra FROM t ORDER BY id";
    if (sqlite3_prepare_v2(db, q, -1, &sel, NULL) != SQLITE_OK) return 44;
    if (sqlite3_column_count(sel) != 6) return 45;
    if (!cl_streq(sqlite3_column_name(sel, 1), "name")) return 46;
    if (sqlite3_stmt_readonly(sel) != 1 || !sqlite3_sql(sel)) return 47;
    if (sqlite3_db_handle(sel) != db || !sqlite3_db_filename(db, "main")) return 48;
    if (!cl_streq(sqlite3_sql(sel), q)) return 48;

    int row = 0;
    while (sqlite3_step(sel) == SQLITE_ROW) {
        if (row >= 5) return 49;
        if (sqlite3_column_int(sel, 0) != row + 1) return 50;
        if (sqlite3_column_type(sel, 1) != SQLITE_TEXT) return 51;
        const unsigned char *txt = sqlite3_column_text(sel, 1);
        if (!txt || strcmp((const char *)txt, names[row]) != 0) return 52;
        if (sqlite3_column_bytes(sel, 1) != (int)cl_strlen(names[row])) return 53;
        if (sqlite3_column_int64(sel, 2) != bigs[row]) return 54;
        double expect_ratio = (double)(row + 1) * 1.25 + 0.5;
        double diff = sqlite3_column_double(sel, 3) - expect_ratio;
        if (diff > 0.0001 || diff < -0.0001) return 55;
        if (sqlite3_column_type(sel, 4) != SQLITE_BLOB || sqlite3_column_bytes(sel, 4) != 5) return 56;
        if (memcmp(sqlite3_column_blob(sel, 4), blob, 5) != 0) return 57;
        if (row == 0) {
            if (sqlite3_column_type(sel, 5) != SQLITE_NULL) return 58;
        } else if (sqlite3_column_type(sel, 5) != SQLITE_TEXT) {
            return 59;
        }
        ++row;
    }
    if (row != 5) return 60;
    if (sqlite3_finalize(sel) != SQLITE_OK) return 61;

    // Constraint violation: duplicate UNIQUE name must return SQLITE_CONSTRAINT (19).
    sqlite3_stmt *dup = NULL;
    if (sqlite3_prepare_v2(db, "INSERT INTO t(id, name) VALUES(?1, ?2)", -1, &dup, NULL) != SQLITE_OK) return 62;
    if (sqlite3_bind_int(dup, 1, 99) != SQLITE_OK ||
        sqlite3_bind_text(dup, 2, "中文乙", -1, SQLITE_TRANSIENT) != SQLITE_OK) return 62;
    if (sqlite3_extended_result_codes(db, 1) != SQLITE_OK) return 61;
    int crc = sqlite3_step(dup);
    if ((crc & 0xFF) != SQLITE_CONSTRAINT || crc != sqlite3_extended_errcode(db)) return 63;
    const char *emsg = sqlite3_errmsg(db);
    if (!emsg || !emsg[0]) return 64;
    if ((sqlite3_errcode(db) & 0xFF) != SQLITE_CONSTRAINT) return 65; // errcode honors extended_result_codes
    if ((sqlite3_extended_errcode(db) & 0xFF) != SQLITE_CONSTRAINT) return 66;
    // Reset + clear bindings and reuse the same prepared statement for a valid insert.
    // sqlite3_reset returns the prior step() result code (SQLITE_CONSTRAINT) on success.
    if (sqlite3_reset(dup) != crc || sqlite3_extended_result_codes(db, 0) != SQLITE_OK ||
        sqlite3_clear_bindings(dup) != SQLITE_OK) return 67;
    if (sqlite3_bind_int(dup, 1, 100) != SQLITE_OK ||
        sqlite3_bind_text(dup, 2, "约束后重绑", -1, SQLITE_TRANSIENT) != SQLITE_OK) return 67;
    if (sqlite3_step(dup) != SQLITE_DONE) return 67;
    if (sqlite3_finalize(dup) != SQLITE_OK) return 68;
    if (sqlite3_next_stmt(db, NULL) != NULL) return 69;
    if (sqlite3_limit(db, SQLITE_LIMIT_LENGTH, -1) < 1024) return 70;

    if (sqlite3_close(db) != SQLITE_OK) return 71;
    printf("SQLITE_MEMORY_TX_DETAIL rows=5 rollback_preserved=1 constraint=%d\n", SQLITE_CONSTRAINT);
    return 0;
}

typedef struct ExecCtx {
    int calls;
    int argc_seen;
    char names_ok;
    char values_ok;
    char buf[512];
    unsigned long pos;
} ExecCtx;

static int exec_cb(void *arg, int argc, char **argv, char **colname) {
    ExecCtx *c = (ExecCtx *)arg;
    ++c->calls;
    if (argc != 2) { c->argc_seen = 1; return 0; }
    if (!colname || !colname[0] || !colname[1]) return 0;
    if (strcmp(colname[0], "k") != 0 || strcmp(colname[1], "v") != 0) c->names_ok = 0;
    if (!argv[0] || !argv[1]) { c->values_ok = 0; return 0; }
    unsigned long kl = cl_strlen(argv[0]);
    unsigned long vl = cl_strlen(argv[1]);
    if (c->pos + kl + vl + 3 >= sizeof(c->buf)) return 1; // abort via non-zero callback return
    for (unsigned long i = 0; i < kl; ++i) c->buf[c->pos++] = argv[0][i];
    c->buf[c->pos++] = '=';
    for (unsigned long i = 0; i < vl; ++i) c->buf[c->pos++] = argv[1][i];
    c->buf[c->pos++] = ';';
    return 0;
}

static int test_file_reopen(const char *tmp) {
    char sub[1024], path[1400];
    if (!cl_join_path(sub, sizeof(sub), tmp, "数据 子目录")) return 11;
    if (!cl_join_path(path, sizeof(path), sub, "测试 数据.sqlite")) return 12;

    sqlite3 *db = NULL;
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if (sqlite3_open_v2(path, &db, flags, NULL) != SQLITE_OK || !db) return 13;
    if (sqlite3_db_readonly(db, "main") != 0) return 14;
    int old_fk = -1;
    if (sqlite3_db_config(db, SQLITE_DBCONFIG_ENABLE_FKEY, 1, &old_fk) != SQLITE_OK) return 15;

    if (!exec_ok(db, "PRAGMA journal_mode=DELETE")) return 16;
    if (!exec_ok(db, "CREATE TABLE kv(k TEXT PRIMARY KEY, v TEXT); BEGIN; INSERT INTO kv VALUES('甲', '值一中文'), ('乙', '值二'), ('丙', 'value-c'); COMMIT;")) return 17;
    if (!exec_ok(db, "BEGIN; UPDATE kv SET v='dirty' WHERE k='甲'; DELETE FROM kv WHERE k='乙'; ROLLBACK;")) return 18;

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "SELECT v FROM kv WHERE k='甲'", -1, &st, NULL) != SQLITE_OK) return 19;
    if (sqlite3_step(st) != SQLITE_ROW) return 20;
    if (strcmp((const char *)sqlite3_column_text(st, 0), "值一中文") != 0) return 21;
    if (sqlite3_finalize(st) != SQLITE_OK) return 22;
    if (sqlite3_close(db) != SQLITE_OK) return 23;

    // Reopen from disk and confirm committed rows survived while rolled-back ones did not.
    db = NULL;
    if (sqlite3_open(path, &db) != SQLITE_OK || !db) return 24;
    if (count_rows(db, "SELECT * FROM kv") != 3) return 25;
    ExecCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.names_ok = 1;
    ctx.values_ok = 1;
    char *errmsg = NULL;
    int rc = sqlite3_exec(db, "SELECT k, v FROM kv ORDER BY k;", exec_cb, &ctx, &errmsg);
    if (errmsg) sqlite3_free(errmsg);
    if (rc != SQLITE_OK || ctx.calls != 3 || ctx.argc_seen != 0 || !ctx.names_ok || !ctx.values_ok) return 26;
    ctx.buf[ctx.pos] = '\0';
    // ORDER BY k orders by UTF-8 byte order: '丙'(U+4E19) < '乙'(U+4E59) < '甲'(U+7532).
    if (strcmp(ctx.buf, "丙=value-c;乙=值二;甲=值一中文;") != 0) {
        printf("exec cb buf=%s\n", ctx.buf);
        return 27;
    }

    // Error path via sqlite3_exec: errmsg allocated by SQLite must be freed with sqlite3_free.
    char *errmsg2 = NULL;
    int erc = sqlite3_exec(db, "SELECT * FROM nonexistent_table_xyz", NULL, NULL, &errmsg2);
    if (erc == SQLITE_OK || !errmsg2) return 28;
    sqlite3_free(errmsg2);

    // sqlite3_close_v2 on a second handle is also exercised cleanly.
    if (sqlite3_close(db) != SQLITE_OK) return 29;
    sqlite3 *db2 = NULL;
    if (sqlite3_open_v2(path, &db2, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) return 30;
    if (sqlite3_db_readonly(db2, "main") != 1) return 31;
    if (sqlite3_close_v2(db2) != SQLITE_OK) return 32;

    printf("SQLITE_FILE_REOPEN_DETAIL persisted=3 cb_rows=%d cb_buf=%s\n", ctx.calls, ctx.buf);
    return 0;
}

static void u16_from_ascii(unsigned short *dst, const char *src) {
    unsigned long i = 0;
    for (; src[i]; ++i) dst[i] = (unsigned short)(unsigned char)src[i];
    dst[i] = 0;
}

static int u16_eq(const unsigned short *a, const unsigned short *b) {
    for (unsigned long i = 0; a[i] || b[i]; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static void sql_double_it(void *ctx, int argc, void **argv) {
    if (argc != 1 || !argv || !argv[0]) { sqlite3_result_null(ctx); return; }
    sqlite3_value *v = (sqlite3_value *)argv[0];
    int t = sqlite3_value_type(v);
    if (t == SQLITE_INTEGER) {
        int iv32 = sqlite3_value_int(v);
        long long iv64 = sqlite3_value_int64(v);
        if (iv64 >= -2147483648LL && iv64 <= 2147483647LL && iv32 != (int)iv64) {
            sqlite3_result_null(ctx);
            return;
        }
        sqlite3_result_int64(ctx, iv64 * 2);
    } else if (t == SQLITE_FLOAT) {
        double d = sqlite3_value_double(v);
        sqlite3_result_int(ctx, (int)(d * 4.0));
    } else if (t == SQLITE_TEXT) {
        const unsigned char *s = sqlite3_value_text(v);
        if (s && sqlite3_value_bytes(v) >= 2) {
            // Prefix check on borrowed text; result uses SQLITE_TRANSIENT so SQLite copies it.
            sqlite3_result_text(ctx, "已见文本", -1, SQLITE_TRANSIENT);
        } else {
            sqlite3_result_int(ctx, -1);
        }
    } else {
        sqlite3_result_null(ctx);
    }
}

static int test_utf16_misc(const char *tmp) {
    (void)tmp;
    // UTF-16LE code units (x86_64 native endianness on both macOS and Linux).
    const unsigned short u16_mem[] = {':', 'm', 'e', 'm', 'o', 'r', 'y', ':', 0};
    sqlite3 *db = NULL;
    if (sqlite3_open16(u16_mem, &db) != SQLITE_OK || !db) return 11;

    unsigned short sql_create[128], sql_insert[128], sql_select[128];
    u16_from_ascii(sql_create, "CREATE TABLE u16(name TEXT)");
    u16_from_ascii(sql_insert, "INSERT INTO u16(name) VALUES(?1)");
    u16_from_ascii(sql_select, "SELECT name FROM u16");

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare16_v2(db, sql_create, -1, &st, NULL) != SQLITE_OK) return 12;
    if (sqlite3_step(st) != SQLITE_DONE || sqlite3_finalize(st) != SQLITE_OK) return 13;

    const unsigned short cn_text[] = {0x4E2D, 0x6587, ':', 'a', '2', 0}; // "中文:a2"
    if (sqlite3_prepare16_v2(db, sql_insert, -1, &st, NULL) != SQLITE_OK) return 14;
    if (sqlite3_bind_text16(st, 1, cn_text, -1, SQLITE_TRANSIENT) != SQLITE_OK) return 15;
    if (sqlite3_step(st) != SQLITE_DONE || sqlite3_finalize(st) != SQLITE_OK) return 16;

    if (sqlite3_prepare16_v2(db, sql_select, -1, &st, NULL) != SQLITE_OK) return 17;
    if (sqlite3_step(st) != SQLITE_ROW) return 18;
    const unsigned short *got = (const unsigned short *)sqlite3_column_text16(st, 0);
    if (!got || !u16_eq(got, cn_text)) return 19;
    if (sqlite3_column_bytes16(st, 0) != 10) return 20;
    const unsigned short *cname = (const unsigned short *)sqlite3_column_name16(st, 0);
    const unsigned short exp_name[] = {'n', 'a', 'm', 'e', 0};
    if (!cname || !u16_eq(cname, exp_name)) return 21;
    if (sqlite3_step(st) != SQLITE_DONE || sqlite3_finalize(st) != SQLITE_OK) return 22;
    if (!sqlite3_errmsg16(db)) return 23;

    // SQLite allocator pairing: sqlite3_malloc/realloc/free and malloc64/realloc64/free.
    unsigned char *p = (unsigned char *)sqlite3_malloc(64);
    if (!p) return 24;
    for (int i = 0; i < 64; ++i) p[i] = (unsigned char)(i ^ 0x5A);
    p = (unsigned char *)sqlite3_realloc(p, 256);
    if (!p) return 25;
    for (int i = 0; i < 64; ++i) if (p[i] != (unsigned char)(i ^ 0x5A)) return 26;
    sqlite3_free(p);

    unsigned char *p2 = (unsigned char *)sqlite3_malloc64(1024);
    if (!p2) return 27;
    p2[0] = 0x11; p2[1023] = 0x22;
    p2 = (unsigned char *)sqlite3_realloc64(p2, 4096);
    if (!p2 || p2[0] != 0x11 || p2[1023] != 0x22) return 28;
    sqlite3_free(p2);

    char *fmt = sqlite3_mprintf("%s|%d|%lld", "标签", 42, 1234567890123LL);
    if (!fmt || strcmp(fmt, "标签|42|1234567890123") != 0) return 29;
    sqlite3_free(fmt); // mprintf memory MUST go back to sqlite3_free, never free()

    if (!sqlite3_libversion() || sqlite3_libversion_number() < 3000000 || !sqlite3_sourceid()) return 30;
    if (sqlite3_keyword_count() <= 0) return 31;
    const char *kw = NULL; int kwlen = 0;
    if (sqlite3_keyword_name(0, &kw, &kwlen) != SQLITE_OK || !kw || kwlen <= 0) return 32;

    // User-defined SQL scalar function exercising sqlite3_value_* and sqlite3_result_*.
    if (sqlite3_create_function(db, "myfn", 1, SQLITE_UTF8, NULL, sql_double_it, NULL, NULL) != SQLITE_OK) return 33;
    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(db, "SELECT myfn(21), myfn('abc'), myfn(NULL), myfn(1234567890123), myfn(2.5)", -1, &q, NULL) != SQLITE_OK) return 34;
    if (sqlite3_step(q) != SQLITE_ROW) return 35;
    if (sqlite3_column_int(q, 0) != 42) return 36;
    if (strcmp((const char *)sqlite3_column_text(q, 1), "已见文本") != 0) return 37;
    if (sqlite3_column_type(q, 2) != SQLITE_NULL) return 38;
    if (sqlite3_column_int64(q, 3) != 2469135780246LL) return 38;
    if (sqlite3_column_int(q, 4) != 10) return 38;
    const char *estr = sqlite3_errstr(SQLITE_CONSTRAINT);
    if (!estr || !estr[0] || !sqlite3_errstr(SQLITE_OK)) return 38;
    if (sqlite3_step(q) != SQLITE_DONE || sqlite3_finalize(q) != SQLITE_OK) return 39;

    // prepare_v3 and prepare (legacy) entry points.
    sqlite3_stmt *p3 = NULL;
    if (sqlite3_prepare_v3(db, "SELECT 7", -1, SQLITE_PREPARE_PERSISTENT, &p3, NULL) != SQLITE_OK) return 40;
    if (sqlite3_step(p3) != SQLITE_ROW || sqlite3_column_int(p3, 0) != 7 || sqlite3_finalize(p3) != SQLITE_OK) return 41;
    sqlite3_stmt *pleg = NULL;
    const char *tail = NULL;
    if (sqlite3_prepare(db, "SELECT 8; SELECT 9;", -1, &pleg, &tail) != SQLITE_OK) return 42;
    if (sqlite3_step(pleg) != SQLITE_ROW || sqlite3_column_int(pleg, 0) != 8 || sqlite3_finalize(pleg) != SQLITE_OK) return 43;
    if (!tail || tail[0] == '\0') return 44;

    // sqlite3_stmt_busy / sqlite3_stmt_next_stmt behavior with an active statement.
    sqlite3_stmt *act = NULL;
    if (sqlite3_prepare_v2(db, "SELECT 1", -1, &act, NULL) != SQLITE_OK) return 45;
    if (sqlite3_stmt_busy(act) != 0) return 46;
    if (sqlite3_next_stmt(db, NULL) != act) return 47;
    if (sqlite3_finalize(act) != SQLITE_OK) return 48;

    if (sqlite3_close(db) != SQLITE_OK) return 49;
    printf("SQLITE_UTF16_MISC_DETAIL libver=%s num=%d kwcount=%d\n", sqlite3_libversion(), sqlite3_libversion_number(), sqlite3_keyword_count());
    return 0;
}

typedef struct CbStats { int trace; int prof; } CbStats;
static void trace_cb(void *ctx, const char *sql) {
    if (sql) ((CbStats *)ctx)->trace++;
}
static void prof_cb(void *ctx, const char *sql, unsigned long long ns) {
    (void)sql; (void)ns;
    ((CbStats *)ctx)->prof++;
}

static int test_config_trace_vtab(const char *tmp) {
    (void)tmp;
    // Must run before sqlite3_initialize/open in this fresh guest process.
    int cfg = sqlite3_config(SQLITE_CONFIG_SINGLETHREAD);
    if (cfg != SQLITE_OK) return 11;
    if (sqlite3_initialize() != SQLITE_OK) return 12;

    sqlite3 *db = NULL;
    if (sqlite3_open(":memory:", &db) != SQLITE_OK) return 13;
    CbStats stats = {0, 0};
    // Profile and trace callbacks are tested independently (deprecated hooks share plumbing).
    sqlite3_profile(db, prof_cb, &stats);
    if (!exec_ok(db, "CREATE TABLE t(a INTEGER); INSERT INTO t VALUES(1),(2),(3);")) return 14;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "SELECT a FROM t WHERE a > 1", -1, &st, NULL) != SQLITE_OK) return 15;
    int rows = 0;
    while (sqlite3_step(st) == SQLITE_ROW) ++rows;
    if (sqlite3_finalize(st) != SQLITE_OK || rows != 2) return 16;
    sqlite3_profile(db, NULL, NULL);
    if (stats.prof == 0) { printf("prof alone still 0\n"); return 17; }

    sqlite3_trace(db, trace_cb, &stats);
    if (!exec_ok(db, "SELECT a FROM t WHERE a < 3")) return 16;
    sqlite3_trace(db, NULL, NULL);
    if (stats.trace == 0 || stats.prof == 0) {
        printf("cb stats trace=%d prof=%d\n", stats.trace, stats.prof);
        return 17;
    }

    // Virtual-table entry points: declare_vtab outside xCreate/xConnect returns MISUSE;
    // create_module only registers the module descriptor (no vtab instantiated).
    if (sqlite3_declare_vtab(db, "CREATE TABLE vt(a)") != SQLITE_MISUSE) return 18;
    sqlite3_module mod;
    memset(&mod, 0, sizeof(mod));
    mod.iVersion = 1;
    if (sqlite3_create_module(db, "registered_only_module", &mod, NULL) != SQLITE_OK) return 19;
    if (sqlite3_file_control(db, "main", 0x7fffffff, NULL) != SQLITE_NOTFOUND) return 20;

    if (sqlite3_close(db) != SQLITE_OK) return 21;
    printf("SQLITE_CONFIG_TRACE_VTAB_DETAIL trace=%d prof=%d cfg=%d\n", stats.trace, stats.prof, cfg);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *tmp = argv[1];
    const char *sub = argv[2];
    if (cl_streq(sub, "memory_tx")) return test_memory_tx(tmp);
    if (cl_streq(sub, "file_reopen")) return test_file_reopen(tmp);
    if (cl_streq(sub, "utf16_misc")) return test_utf16_misc(tmp);
    if (cl_streq(sub, "config_trace_vtab")) return test_config_trace_vtab(tmp);
    return 3;
}
