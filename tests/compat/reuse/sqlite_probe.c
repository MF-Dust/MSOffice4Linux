/* D9.5 SQLite ABI, ownership, and transaction probe (host C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>

static int failures = 0;
#define CHECK(cond, name) do { \
    if (cond) { printf("PASS_%s=1\n", name); } \
    else { printf("PASS_%s=0\n", name); failures++; } \
} while (0)

static void to_u16le(const char *ascii, unsigned short *out, size_t max_out) {
    size_t i = 0;
    for (; ascii[i] && i + 1 < max_out; i++) out[i] = (unsigned char)ascii[i];
    out[i] = 0;
}

static int u16_to_utf8_simple(const unsigned short *in, char *out, size_t max_out) {
    /* Only for BMP characters without surrogates (our test strings are BMP). */
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 4 < max_out; i++) {
        unsigned short c = in[i];
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xc0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 0x3f)); }
        else { out[o++] = (char)(0xe0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 0x3f)); out[o++] = (char)(0x80 | (c & 0x3f)); }
    }
    out[o] = 0;
    return (int)o;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: sqlite_probe TMPDIR\n"); return 2; }

    printf("sqlite3_libversion=%s\n", sqlite3_libversion());
    printf("sqlite3_libversion_number=%d\n", sqlite3_libversion_number());
    printf("SQLITE_OK=%d\nSQLITE_ERROR=%d\nSQLITE_BUSY=%d\nSQLITE_LOCKED=%d\nSQLITE_ABORT=%d\nSQLITE_READONLY=%d\nSQLITE_CONSTRAINT=%d\nSQLITE_MISUSE=%d\nSQLITE_ROW=%d\nSQLITE_DONE=%d\n",
           SQLITE_OK, SQLITE_ERROR, SQLITE_BUSY, SQLITE_LOCKED, SQLITE_ABORT, SQLITE_READONLY,
           SQLITE_CONSTRAINT, SQLITE_MISUSE, SQLITE_ROW, SQLITE_DONE);
    printf("SQLITE_OPEN_READONLY=%d\nSQLITE_OPEN_READWRITE=%d\nSQLITE_OPEN_CREATE=%d\nSQLITE_OPEN_URI=%d\nSQLITE_OPEN_FULLMUTEX=%d\nSQLITE_CONSTRAINT_PRIMARYKEY=%d\n",
           SQLITE_OPEN_READONLY, SQLITE_OPEN_READWRITE, SQLITE_OPEN_CREATE, SQLITE_OPEN_URI,
           SQLITE_OPEN_FULLMUTEX, SQLITE_CONSTRAINT_PRIMARYKEY);
    printf("sizeof_sqlite3_ptr=%zu\nsizeof_sqlite3_stmt_ptr=%zu\n", sizeof(sqlite3 *), sizeof(sqlite3_stmt *));

    int ts_before = sqlite3_threadsafe();
    printf("sqlite3_threadsafe_before_init=%d\n", ts_before);
    int cfg_ser = sqlite3_config(SQLITE_CONFIG_SERIALIZED);
    printf("sqlite3_config_SERIALIZED_before_init=%d\n", cfg_ser);
    CHECK(ts_before != 0, "threadsafe_compile_flag_nonzero");
    CHECK(cfg_ser == SQLITE_OK, "config_serialized_before_init");

    int init_rc = sqlite3_initialize();
    int cfg_after = sqlite3_config(SQLITE_CONFIG_SERIALIZED);
    printf("sqlite3_initialize_rc=%d\nsqlite3_config_SERIALIZED_after_init=%d\n", init_rc, cfg_after);
    printf("compileoption_THREADSAFE=%d\ncompileoption_OMIT_VIRTUALTABLE=%d\n",
           sqlite3_compileoption_used("THREADSAFE"), sqlite3_compileoption_used("OMIT_VIRTUALTABLE"));
    CHECK(init_rc == SQLITE_OK, "initialize");
    CHECK(sqlite3_compileoption_used("OMIT_VIRTUALTABLE") == 0, "virtual_table_enabled");

    /* In-memory transaction & prepared statement tests */
    sqlite3 *db = NULL;
    int rc_open = sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, NULL);
    CHECK(rc_open == SQLITE_OK && db != NULL, "open_memory");

    void *trace_prev = sqlite3_trace(db, NULL, NULL);
    void *profile_prev = sqlite3_profile(db, NULL, NULL);
    printf("sqlite3_trace_null_prev_ptr=%p\nsqlite3_profile_null_prev_ptr=%p\n", trace_prev, profile_prev);

    char *errmsg = NULL;
    int rc_exec = sqlite3_exec(db,
        "CREATE TABLE items(id INTEGER PRIMARY KEY, zh TEXT, n INTEGER, b BLOB);"
        "INSERT INTO items VALUES(1, '初始', 10, x'00FF');",
        NULL, NULL, &errmsg);
    printf("exec_create_insert_rc=%d errmsg=%s\n", rc_exec, errmsg ? errmsg : "(null)");
    if (errmsg) { sqlite3_free(errmsg); errmsg = NULL; }
    CHECK(rc_exec == SQLITE_OK, "exec_create_insert");

    /* Prepared insert with named parameter binding */
    sqlite3_stmt *ins = NULL;
    int prep_ins = sqlite3_prepare_v2(db, "INSERT INTO items(id, zh, n) VALUES(:id, :zh, :n)", -1, &ins, NULL);
    CHECK(prep_ins == SQLITE_OK, "prepare_insert");
    int idx_id = sqlite3_bind_parameter_index(ins, ":id");
    int idx_zh = sqlite3_bind_parameter_index(ins, ":zh");
    int idx_n = sqlite3_bind_parameter_index(ins, ":n");
    printf("param_idx_id=%d\nparam_idx_zh=%d\nparam_idx_n=%d\n", idx_id, idx_zh, idx_n);
    CHECK(idx_id == 1 && idx_zh == 2 && idx_n == 3, "bind_parameter_index_named");

    rc_exec = sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
    sqlite3_bind_int(ins, idx_id, 2);
    sqlite3_bind_text(ins, idx_zh, "中文条目二🎉", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(ins, idx_n, 20);
    int s2 = sqlite3_step(ins);
    int ch2 = sqlite3_changes(db);
    sqlite3_reset(ins);
    sqlite3_clear_bindings(ins);
    int rc_commit = sqlite3_exec(db, "COMMIT", NULL, NULL, NULL);
    printf("insert_commit_step=%d\ninsert_commit_changes=%d\ninsert_commit_rc=%d\n", s2, ch2, rc_commit);
    CHECK(s2 == SQLITE_DONE && ch2 == 1 && rc_commit == SQLITE_OK, "insert_commit_visible");

    /* Uncommitted insert then ROLLBACK */
    sqlite3_bind_int(ins, idx_id, 3);
    sqlite3_bind_text(ins, idx_zh, "未提交第三行", -1, SQLITE_STATIC);
    sqlite3_bind_int(ins, idx_n, 30);
    int rc_b3 = sqlite3_exec(db, "BEGIN", NULL, NULL, NULL);
    int s3 = sqlite3_step(ins);
    int rb = sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_finalize(ins);

    sqlite3_stmt *sel = NULL;
    sqlite3_prepare_v2(db, "SELECT id, zh, n FROM items ORDER BY id", -1, &sel, NULL);
    int row_count = 0;
    const char *first_zh_ptr = NULL;
    while (sqlite3_step(sel) == SQLITE_ROW) {
        int cid = sqlite3_column_int(sel, 0);
        const unsigned char *ct = sqlite3_column_text(sel, 1);
        int ctype = sqlite3_column_type(sel, 1);
        int cbytes = sqlite3_column_bytes(sel, 1);
        (void)first_zh_ptr;
        if (row_count == 0) {
            first_zh_ptr = (const char *)ct;
            printf("col0_id=%d\ncol1_type=%d\ncol1_bytes=%d\ncol1_text=%s\n", cid, ctype, cbytes, ct ? (const char *)ct : "(null)");
            /* Do NOT free first_zh_ptr: owned by SQLite statement until next step/finalize. */
        }
        row_count++;
    }
    sqlite3_finalize(sel);
    printf("rows_after_rollback=%d\nrows_expected=2\n", row_count);
    CHECK(rc_b3 == SQLITE_OK && s3 == SQLITE_DONE && rb == SQLITE_OK && row_count == 2, "rollback_not_visible");

    /* Column text lifetime: pointer valid until next step/reset/finalize; must not be freed by caller */
    sqlite3_stmt *sel2 = NULL;
    int prep_sel2 = sqlite3_prepare_v2(db, "SELECT zh FROM items WHERE id=1", -1, &sel2, NULL);
    int st_a = sel2 ? sqlite3_step(sel2) : -999;
    const unsigned char *tptr = sqlite3_column_text(sel2, 0);
    char saved[64];
    snprintf(saved, sizeof(saved), "%s", tptr ? (const char *)tptr : "");
    int step_next = sqlite3_step(sel2);
    printf("sel2_next_step_rc=%d\n", step_next);
    sqlite3_finalize(sel2);
    printf("prep_sel2_rc=%d\nsel2_step_rc=%d\ncolumn_text_before_finalize=%s\n", prep_sel2, st_a, saved);
    CHECK(prep_sel2 == SQLITE_OK && st_a == SQLITE_ROW && strcmp(saved, "初始") == 0, "column_text_lifetime_no_free");

    /* Constraint error code and errmsg */
    sqlite3_stmt *dup = NULL;
    sqlite3_prepare_v2(db, "INSERT INTO items(id, zh) VALUES(1, 'duplicate')", -1, &dup, NULL);
    int step_dup = sqlite3_step(dup);
    int ext_dup = sqlite3_extended_errcode(db);
    const char *emsg = sqlite3_errmsg(db);
    sqlite3_finalize(dup);
    printf("constraint_step_rc=%d\nextended_errcode=%d\nconstraint_errmsg=%s\n", step_dup, ext_dup, emsg ? emsg : "(null)");
    CHECK(step_dup == SQLITE_CONSTRAINT && ext_dup != 0 && emsg && emsg[0] != 0, "constraint_error_code_and_errmsg");

    /* sqlite3_malloc / free and sqlite3_mprintf / sqlite3_free */
    void *mp = sqlite3_malloc(256);
    memset(mp, 0x5a, 256);
    sqlite3_free(mp);
    char *fm = sqlite3_mprintf("值:%d/%%s", 7);
    int fm_ok = (fm && strcmp(fm, "值:7/%s") == 0);
    sqlite3_free(fm);
    sqlite3_free(NULL);
    CHECK(mp != NULL && fm_ok, "malloc_mprintf_free_pair");

    /* UTF-16 bindings */
    sqlite3_stmt *u16s = NULL;
    unsigned short sql16[256];
    to_u16le("INSERT INTO items(id, zh) VALUES(?, ?)", sql16, 256);
    int p16 = sqlite3_prepare16_v2(db, sql16, -1, &u16s, NULL);
    const unsigned short zh16[] = {0x4e2d, 0x6587, 0x0035, 0x0036, 0x0000}; /* 中文56 */
    sqlite3_bind_int(u16s, 1, 5);
    sqlite3_bind_text16(u16s, 2, zh16, (int)(sizeof(zh16) - 2), SQLITE_TRANSIENT);
    int s16 = sqlite3_step(u16s);
    sqlite3_finalize(u16s);

    sqlite3_stmt *q16 = NULL;
    unsigned short qsql[128];
    to_u16le("SELECT zh FROM items WHERE id=5", qsql, 128);
    int pq16 = sqlite3_prepare16_v2(db, qsql, -1, &q16, NULL);
    int sq16 = sqlite3_step(q16);
    const void *col16 = sqlite3_column_text16(q16, 0);
    int b16 = sqlite3_column_bytes16(q16, 0);
    char conv[64];
    conv[0] = 0;
    if (col16) u16_to_utf8_simple((const unsigned short *)col16, conv, sizeof(conv));
    printf("utf16_insert_prep=%d\nutf16_insert_step=%d\nutf16_select_prep=%d\nutf16_select_step=%d\nutf16_b16=%d\nutf16_text=%s\n",
           p16, s16, pq16, sq16, b16, conv);
    int u16_ok = (p16 == SQLITE_OK && s16 == SQLITE_DONE && pq16 == SQLITE_OK && sq16 == SQLITE_ROW && strcmp(conv, "中文56") == 0);
    sqlite3_finalize(q16);
    CHECK(u16_ok, "utf16_bind_and_column");
    sqlite3_close(db);

    /* File DB persistence at non-ASCII path + reopen */
    char fpath[1024];
    snprintf(fpath, sizeof(fpath), "%s/中文目录/持久化-测试.sqlite", argv[1]);
    sqlite3 *fdb = NULL;
    int fo1 = sqlite3_open_v2(fpath, &fdb, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
    sqlite3_exec(fdb, "CREATE TABLE IF NOT EXISTS kv(k TEXT PRIMARY KEY, v TEXT);", NULL, NULL, NULL);
    sqlite3_exec(fdb, "BEGIN", NULL, NULL, NULL);
    sqlite3_stmt *fi = NULL;
    sqlite3_prepare_v2(fdb, "INSERT OR REPLACE INTO kv VALUES('k1', '持久化值✓')", -1, &fi, NULL);
    int fs = sqlite3_step(fi);
    sqlite3_finalize(fi);
    int fc = sqlite3_exec(fdb, "COMMIT", NULL, NULL, NULL);
    int fcl = sqlite3_close(fdb);

    sqlite3 *fdb2 = NULL;
    int fo2 = sqlite3_open_v2(fpath, &fdb2, SQLITE_OPEN_READWRITE, NULL);
    sqlite3_stmt *fq = NULL;
    int fpq = sqlite3_prepare_v2(fdb2, "SELECT v FROM kv WHERE k='k1'", -1, &fq, NULL);
    int fqs = sqlite3_step(fq);
    const char *fv = (const char *)sqlite3_column_text(fq, 0);
    int match = (fv && strcmp(fv, "持久化值✓") == 0);
    printf("file_open1=%d\nfile_step1=%d\nfile_commit=%d\nfile_close=%d\nfile_reopen=%d\nfile_prep2=%d\nfile_step2=%d\nfile_value=%s\n",
           fo1, fs, fc, fcl, fo2, fpq, fqs, fv ? fv : "(null)");
    sqlite3_finalize(fq);
    sqlite3_close(fdb2);
    CHECK(match, "file_db_persist_reopen");

    printf("FAILURES=%d\nRESULT=%s\n", failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
