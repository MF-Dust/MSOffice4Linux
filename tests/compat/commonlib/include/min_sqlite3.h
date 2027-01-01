// Minimal SQLite3 ABI declarations (opaque handles, LP64 SysV C ABI).
#ifndef COMMONLIB_MIN_SQLITE3_H
#define COMMONLIB_MIN_SQLITE3_H

typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
typedef struct sqlite3_value sqlite3_value;
typedef struct sqlite3_context sqlite3_context;

// Minimal sqlite3_module prefix (only iVersion used in registration test).
typedef struct sqlite3_module {
    int iVersion;
    // Remaining function-pointer slots are zeroed by the caller; size only.
    void *rest[26];
} sqlite3_module;

#define SQLITE_TRANSIENT ((void (*)(void *))-1)
#define SQLITE_STATIC ((void (*)(void *))0)

#define SQLITE_OK 0
#define SQLITE_ERROR 1
#define SQLITE_INTERNAL 2
#define SQLITE_PERM 3
#define SQLITE_ABORT 4
#define SQLITE_BUSY 5
#define SQLITE_LOCKED 6
#define SQLITE_NOMEM 7
#define SQLITE_READONLY 8
#define SQLITE_INTERRUPT 9
#define SQLITE_IOERR 10
#define SQLITE_CORRUPT 11
#define SQLITE_NOTFOUND 12
#define SQLITE_FULL 13
#define SQLITE_CANTOPEN 14
#define SQLITE_PROTOCOL 15
#define SQLITE_EMPTY 16
#define SQLITE_SCHEMA 17
#define SQLITE_TOOBIG 18
#define SQLITE_CONSTRAINT 19
#define SQLITE_MISMATCH 20
#define SQLITE_MISUSE 21
#define SQLITE_NOLFS 22
#define SQLITE_AUTH 23
#define SQLITE_FORMAT 24
#define SQLITE_RANGE 25
#define SQLITE_NOTADB 26
#define SQLITE_ROW 100
#define SQLITE_DONE 101
#define SQLITE_INTEGER 1
#define SQLITE_FLOAT 2
#define SQLITE_TEXT 3
#define SQLITE_BLOB 4
#define SQLITE_NULL 5
#define SQLITE_UTF8 1
#define SQLITE_UTF16LE 2
#define SQLITE_UTF16BE 3
#define SQLITE_UTF16 4
#define SQLITE_UTF16_ALIGNED 8
#define SQLITE_OPEN_READONLY 0x00000001
#define SQLITE_OPEN_READWRITE 0x00000002
#define SQLITE_OPEN_CREATE 0x00000004
#define SQLITE_OPEN_DELETEONCLOSE 0x00000008
#define SQLITE_OPEN_EXCLUSIVE 0x00000010
#define SQLITE_OPEN_AUTOPROXY 0x00000020
#define SQLITE_OPEN_URI 0x00000040
#define SQLITE_OPEN_MEMORY 0x00000080
#define SQLITE_OPEN_MAIN_DB 0x00000100
#define SQLITE_OPEN_FULLMUTEX 0x00010000
#define SQLITE_OPEN_NOMUTEX 0x00008000
#define SQLITE_CONFIG_SINGLETHREAD 1
#define SQLITE_CONFIG_MULTITHREAD 2
#define SQLITE_CONFIG_SERIALIZED 3
#define SQLITE_DBCONFIG_ENABLE_FKEY 1002
#define SQLITE_DBCONFIG_ENABLE_TRIGGER 1003
#define SQLITE_PREPARE_PERSISTENT 0x01
#define SQLITE_LIMIT_LENGTH 0
#define SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION 1005

int sqlite3_open(const char *filename, sqlite3 **ppDb);
int sqlite3_open_v2(const char *filename, sqlite3 **ppDb, int flags, const char *zVfs);
int sqlite3_open16(const void *filename, sqlite3 **ppDb);
int sqlite3_close(sqlite3 *db);
int sqlite3_close_v2(sqlite3 *db);
const char *sqlite3_errmsg(sqlite3 *db);
const void *sqlite3_errmsg16(sqlite3 *db);
int sqlite3_errcode(sqlite3 *db);
int sqlite3_extended_errcode(sqlite3 *db);
const char *sqlite3_errstr(int code);
int sqlite3_extended_result_codes(sqlite3 *db, int onoff);
int sqlite3_busy_timeout(sqlite3 *db, int ms);
int sqlite3_exec(sqlite3 *db, const char *sql, int (*cb)(void *, int, char **, char **), void *arg, char **errmsg);
int sqlite3_prepare(sqlite3 *db, const char *zSql, int nByte, sqlite3_stmt **ppStmt, const char **pzTail);
int sqlite3_prepare_v2(sqlite3 *db, const char *zSql, int nByte, sqlite3_stmt **ppStmt, const char **pzTail);
int sqlite3_prepare_v3(sqlite3 *db, const char *zSql, int nByte, unsigned int prepFlags, sqlite3_stmt **ppStmt, const char **pzTail);
int sqlite3_prepare16_v2(sqlite3 *db, const void *zSql, int nByte, sqlite3_stmt **ppStmt, const void **pzTail);
int sqlite3_step(sqlite3_stmt *stmt);
int sqlite3_finalize(sqlite3_stmt *stmt);
int sqlite3_reset(sqlite3_stmt *stmt);
int sqlite3_clear_bindings(sqlite3_stmt *stmt);
int sqlite3_bind_parameter_index(sqlite3_stmt *stmt, const char *zName);
int sqlite3_bind_parameter_count(sqlite3_stmt *stmt);
const char *sqlite3_bind_parameter_name(sqlite3_stmt *stmt, int i);
int sqlite3_bind_null(sqlite3_stmt *stmt, int i);
int sqlite3_bind_int(sqlite3_stmt *stmt, int i, int v);
int sqlite3_bind_int64(sqlite3_stmt *stmt, int i, long long v);
int sqlite3_bind_double(sqlite3_stmt *stmt, int i, double v);
int sqlite3_bind_text(sqlite3_stmt *stmt, int i, const char *text, int n, void (*dtor)(void *));
int sqlite3_bind_text16(sqlite3_stmt *stmt, int i, const void *text, int n, void (*dtor)(void *));
int sqlite3_bind_blob(sqlite3_stmt *stmt, int i, const void *data, int n, void (*dtor)(void *));
int sqlite3_column_count(sqlite3_stmt *stmt);
const char *sqlite3_column_name(sqlite3_stmt *stmt, int i);
const void *sqlite3_column_name16(sqlite3_stmt *stmt, int i);
int sqlite3_column_type(sqlite3_stmt *stmt, int i);
int sqlite3_column_int(sqlite3_stmt *stmt, int i);
long long sqlite3_column_int64(sqlite3_stmt *stmt, int i);
double sqlite3_column_double(sqlite3_stmt *stmt, int i);
const unsigned char *sqlite3_column_text(sqlite3_stmt *stmt, int i);
const void *sqlite3_column_text16(sqlite3_stmt *stmt, int i);
const void *sqlite3_column_blob(sqlite3_stmt *stmt, int i);
int sqlite3_column_bytes(sqlite3_stmt *stmt, int i);
int sqlite3_column_bytes16(sqlite3_stmt *stmt, int i);
long long sqlite3_last_insert_rowid(sqlite3 *db);
int sqlite3_changes(sqlite3 *db);
int sqlite3_total_changes(sqlite3 *db);
int sqlite3_libversion_number(void);
const char *sqlite3_libversion(void);
const char *sqlite3_sourceid(void);
void *sqlite3_malloc(int n);
void *sqlite3_malloc64(unsigned long long n);
void *sqlite3_realloc(void *p, int n);
void *sqlite3_realloc64(void *p, unsigned long long n);
void sqlite3_free(void *p);
char *sqlite3_mprintf(const char *fmt, ...);
int sqlite3_keyword_count(void);
int sqlite3_keyword_name(int n, const char **pzName, int *pnLen);
int sqlite3_initialize(void);
int sqlite3_config(int op, ...);
int sqlite3_db_config(sqlite3 *db, int op, ...);
int sqlite3_create_module(sqlite3 *db, const char *zName, const sqlite3_module *p, void *pClientData);
int sqlite3_declare_vtab(sqlite3 *db, const char *zSQL);
int sqlite3_file_control(sqlite3 *db, const char *zDbName, int op, void *pArg);
void *sqlite3_profile(sqlite3 *db, void (*xProf)(void *, const char *, unsigned long long), void *pArg);
void *sqlite3_trace(sqlite3 *db, void (*xTrace)(void *, const char *), void *pArg);
int sqlite3_value_int(sqlite3_value *v);
long long sqlite3_value_int64(sqlite3_value *v);
double sqlite3_value_double(sqlite3_value *v);
const unsigned char *sqlite3_value_text(sqlite3_value *v);
int sqlite3_value_type(sqlite3_value *v);
int sqlite3_value_bytes(sqlite3_value *v);
const char *sqlite3_sql(sqlite3_stmt *stmt);
int sqlite3_db_readonly(sqlite3 *db, const char *zDbName);
const char *sqlite3_db_filename(sqlite3 *db, const char *zDbName);
sqlite3 *sqlite3_db_handle(sqlite3_stmt *stmt);
int sqlite3_get_autocommit(sqlite3 *db);
int sqlite3_limit(sqlite3 *db, int id, int newVal);
int sqlite3_stmt_readonly(sqlite3_stmt *stmt);
int sqlite3_stmt_busy(sqlite3_stmt *stmt);
sqlite3_stmt *sqlite3_next_stmt(sqlite3 *db, sqlite3_stmt *pStmt);
int sqlite3_create_function(sqlite3 *db, const char *zFunctionName, int nArg, int eTextRep, void *pApp, void (*xFunc)(void *, int, void **), void (*xStep)(void *, int, void **), void (*xFinal)(void *));
void sqlite3_result_int(void *ctx, int v);
void sqlite3_result_int64(void *ctx, long long v);
void sqlite3_result_text(void *ctx, const char *text, int n, void (*dtor)(void *));
void sqlite3_result_null(void *ctx);

#endif
