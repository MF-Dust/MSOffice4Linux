/* M3 guest test: LaunchServices schema recovery from a partial database.
 * Simulates an interrupted launchservicesd schema creation (globals table
 * exists without a version row) and verifies the installed schema is
 * idempotent and creates all registry tables. */
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); failures++; } } while (0)

static int table_exists(sqlite3 *db, const char *name)
{
    sqlite3_stmt *stmt = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1", -1, &stmt, NULL) != SQLITE_OK)
        return 0;
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW)
        found = 1;
    sqlite3_finalize(stmt);
    return found;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *dbpath = "/tmp/m3_lsd_schema_test.db";
    unlink(dbpath);
    sqlite3 *db = NULL;
    CHECK(sqlite3_open(dbpath, &db) == SQLITE_OK, "open test database");
    char *err = NULL;
    CHECK(sqlite3_exec(db, "CREATE TABLE `globals` (`key` TEXT PRIMARY KEY, `value` TEXT);", NULL, NULL, &err) == SQLITE_OK,
          "create partial globals-only schema");
    if (err) { sqlite3_free(err); err = NULL; }

    const char *schema_path = "/System/Library/Frameworks/CoreServices.framework/Versions/A/Resources/launchservicesd-schema.sql";
    FILE *f = fopen(schema_path, "rb");
    CHECK(f != NULL, "read installed launchservicesd schema resource");
    if (f == NULL) {
        sqlite3_close(db);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *schema = (char *)malloc((size_t)len + 1);
    size_t got = fread(schema, 1, (size_t)len, f);
    fclose(f);
    schema[got] = '\0';

    CHECK(sqlite3_exec(db, "BEGIN;", NULL, NULL, &err) == SQLITE_OK, "begin schema transaction");
    int rc = sqlite3_exec(db, schema, NULL, NULL, &err);
    CHECK(rc == SQLITE_OK, "apply schema over partial globals table");
    if (err) { printf("INFO sqlite error: %s\n", err); sqlite3_free(err); err = NULL; }
    CHECK(sqlite3_exec(db, "COMMIT;", NULL, NULL, &err) == SQLITE_OK, "commit schema transaction");
    if (err) { sqlite3_free(err); err = NULL; }

    CHECK(table_exists(db, "uti"), "uti table created");
    CHECK(table_exists(db, "uti_conforms"), "uti_conforms table created");
    CHECK(table_exists(db, "uti_tag"), "uti_tag table created");
    CHECK(table_exists(db, "app_doc"), "app_doc table created");
    CHECK(table_exists(db, "app_doc_extension"), "app_doc_extension table created");
    CHECK(table_exists(db, "bundle"), "bundle table created");
    CHECK(table_exists(db, "bundle_url_type"), "bundle_url_type table created");

    sqlite3_stmt *stmt = NULL;
    int version = -1;
    if (sqlite3_prepare_v2(db, "SELECT value FROM globals WHERE key='version'", -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW)
            version = atoi((const char *)sqlite3_column_text(stmt, 0));
        sqlite3_finalize(stmt);
    }
    CHECK(version == 3, "version row inserted by idempotent schema");

    /* Applying the schema a second time must also succeed (recovery is repeatable). */
    err = NULL;
    rc = sqlite3_exec(db, schema, NULL, NULL, &err);
    CHECK(rc == SQLITE_OK, "schema is idempotent on second apply");
    if (err) { sqlite3_free(err); err = NULL; }

    free(schema);
    sqlite3_close(db);
    unlink(dbpath);
    printf("LAUNCHSERVICES_SCHEMA_TEST_%s fails=%d\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
