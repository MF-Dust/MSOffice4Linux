// Host zlib / SQLite / libxml2 bindings with verified LP64 layouts.
#include "common_libs.h"

#include <zlib.h>
#include <sqlite3.h>
#include <libxml/parser.h>
#include <libxml/parserInternals.h>
#include <libxml/tree.h>
#include <libxml/xmlerror.h>
#include <libxml/xmlmemory.h>
#include <libxml/xmlstring.h>
#include <libxml/xmlIO.h>
#include <libxml/xmlreader.h>
#include <libxml/xmlregexp.h>
#include <libxml/xpath.h>
#include <libxml/xpathInternals.h>
#include <libxml/SAX2.h>
#include <libxml/entities.h>
#include <libxml/xmlversion.h>

#include <cstddef>
#include <cstring>
#include <mutex>

// Pin the LP64 layout shared by the macOS x86_64 SDK and the Linux x86_64 host.
static_assert(sizeof(z_stream) == 112);
static_assert(offsetof(z_stream, next_in) == 0);
static_assert(offsetof(z_stream, avail_in) == 8);
static_assert(offsetof(z_stream, total_in) == 16);
static_assert(offsetof(z_stream, next_out) == 24);
static_assert(offsetof(z_stream, avail_out) == 32);
static_assert(offsetof(z_stream, total_out) == 40);
static_assert(offsetof(z_stream, msg) == 48);
static_assert(offsetof(z_stream, state) == 56);
static_assert(offsetof(z_stream, zalloc) == 64);
static_assert(offsetof(z_stream, zfree) == 72);
static_assert(offsetof(z_stream, opaque) == 80);
static_assert(offsetof(z_stream, data_type) == 88);
static_assert(offsetof(z_stream, adler) == 96);
static_assert(offsetof(z_stream, reserved) == 104);
static_assert(sizeof(xmlNode) == 120);
static_assert(offsetof(xmlNode, type) == 8);
static_assert(offsetof(xmlNode, name) == 16);
static_assert(offsetof(xmlNode, children) == 24);
static_assert(offsetof(xmlNode, last) == 32);
static_assert(offsetof(xmlNode, parent) == 40);
static_assert(offsetof(xmlNode, next) == 48);
static_assert(offsetof(xmlNode, prev) == 56);
static_assert(offsetof(xmlNode, doc) == 64);
static_assert(offsetof(xmlNode, ns) == 72);
static_assert(offsetof(xmlNode, content) == 80);
static_assert(offsetof(xmlNode, properties) == 88);
static_assert(offsetof(xmlNode, line) == 112);
static_assert(offsetof(xmlNode, extra) == 114);
static_assert(sizeof(xmlDoc) == 176);
static_assert(offsetof(xmlDoc, type) == 8);
static_assert(offsetof(xmlDoc, children) == 24);
static_assert(offsetof(xmlDoc, encoding) == 112);
static_assert(offsetof(xmlDoc, version) == 104);
static_assert(offsetof(xmlDoc, URL) == 136);
static_assert(offsetof(xmlDoc, charset) == 144);
static_assert(offsetof(xmlDoc, parseFlags) == 168);
static_assert(offsetof(xmlDoc, properties) == 172);
static_assert(sizeof(xmlNs) == 48);
static_assert(offsetof(xmlNs, next) == 0);
static_assert(offsetof(xmlNs, type) == 8);
static_assert(offsetof(xmlNs, href) == 16);
static_assert(offsetof(xmlNs, prefix) == 24);
// xmlAttr shares all 12 SDK fields (0..95); host appends a trailing id field at 96.
static_assert(sizeof(xmlAttr) >= 96);
static_assert(offsetof(xmlAttr, name) == 16);
static_assert(offsetof(xmlAttr, children) == 24);
static_assert(offsetof(xmlAttr, doc) == 64);
static_assert(offsetof(xmlAttr, ns) == 72);
static_assert(offsetof(xmlAttr, atype) == 80);
static_assert(offsetof(xmlAttr, psvi) == 88);
static_assert(sizeof(xmlError) == 88);
static_assert(offsetof(xmlError, domain) == 0);
static_assert(offsetof(xmlError, code) == 4);
static_assert(offsetof(xmlError, message) == 8);
static_assert(offsetof(xmlError, level) == 16);
static_assert(offsetof(xmlError, line) == 32);
static_assert(offsetof(xmlError, int1) == 64);
static_assert(offsetof(xmlError, node) == 80);
static_assert(sizeof(xmlSAXHandler) == 256);
static_assert(offsetof(xmlSAXHandler, startElement) == 112);
static_assert(offsetof(xmlSAXHandler, characters) == 136);
static_assert(offsetof(xmlSAXHandler, initialized) == 216);
static_assert(offsetof(xmlSAXHandler, startElementNs) == 232);
static_assert(sizeof(xmlXPathObject) == 72);
static_assert(offsetof(xmlXPathObject, type) == 0);
static_assert(offsetof(xmlXPathObject, nodesetval) == 8);
static_assert(offsetof(xmlXPathObject, floatval) == 24);
static_assert(offsetof(xmlXPathObject, stringval) == 32);
static_assert(sizeof(xmlNodeSet) == 16);
static_assert(offsetof(xmlNodeSet, nodeNr) == 0);
static_assert(offsetof(xmlNodeSet, nodeTab) == 8);
static_assert(SQLITE_OK == 0 && SQLITE_CONSTRAINT == 19 && SQLITE_ROW == 100 && SQLITE_DONE == 101);
static_assert(Z_OK == 0 && Z_DATA_ERROR == -3 && Z_BUF_ERROR == -5 && Z_STREAM_END == 1);
static_assert(XML_PARSE_NONET == 2048 && XML_ELEMENT_NODE == 1 && XML_TEXT_NODE == 3);

namespace guest_commonlibs {
namespace {

xmlExternalEntityLoader g_saved_loader = NULL;

// libxml2 2.15 routes the main xmlReadFile() input through the external entity
// loader as well. Each explicit wrap_xmlReadFile call opens a thread-local scope
// with a budget of exactly one matching main-document URL load; every external
// entity load (and all subsequent loads in the scope) returns NULL.
thread_local const char *t_main_doc_url = NULL;
thread_local int t_main_doc_budget = 0;

xmlParserInput *deny_external_entity_loader(const char *url, const char *id, xmlParserCtxt *ctxt) {
    if (t_main_doc_budget > 0 && t_main_doc_url && url && std::strcmp(url, t_main_doc_url) == 0) {
        --t_main_doc_budget;
        if (g_saved_loader)
            return g_saved_loader(url, id, ctxt);
    }
    return NULL;
}

void ensure_xml_security() {
    static std::once_flag once;
    std::call_once(once, [] {
        xmlInitParser();
        g_saved_loader = xmlGetExternalEntityLoader();
        xmlSetExternalEntityLoader(deny_external_entity_loader);
    });
}

// Remote schemes (http:, https:, ftp:, data:, etc.) are refused on filename/URL entry points.
bool is_remote_scheme(const char *url) {
    if (!url) return false;
    const char *sep = std::strstr(url, "://");
    if (!sep) return false;
    return std::strncmp(url, "file://", 7) != 0 || sep - url != 4;
}

} // namespace

unsigned long wrap_adler32(unsigned long adler, const unsigned char *buf, unsigned int len) {
    return adler32(adler, buf, len);
}

unsigned long wrap_crc32(unsigned long crc, const unsigned char *buf, unsigned int len) {
    return crc32(crc, buf, len);
}

int wrap_compress(unsigned char *dest, unsigned long *destLen, const unsigned char *source, unsigned long sourceLen) {
    return compress(dest, destLen, source, sourceLen);
}

int wrap_compress2(unsigned char *dest, unsigned long *destLen, const unsigned char *source, unsigned long sourceLen, int level) {
    return compress2(dest, destLen, source, sourceLen, level);
}

int wrap_uncompress(unsigned char *dest, unsigned long *destLen, const unsigned char *source, unsigned long sourceLen) {
    return uncompress(dest, destLen, source, sourceLen);
}

unsigned long wrap_compressBound(unsigned long sourceLen) {
    return compressBound(sourceLen);
}

const char * wrap_zlibVersion() {
    return zlibVersion();
}

unsigned long wrap_zlibCompileFlags() {
    return zlibCompileFlags();
}

int wrap_deflateInit_(void *strm, int level, const char *version, int stream_size) {
    return deflateInit_(static_cast<z_stream *>(strm), level, version, stream_size);
}

int wrap_deflateInit2_(void *strm, int level, int method, int windowBits, int memLevel, int strategy, const char *version, int stream_size) {
    return deflateInit2_(static_cast<z_stream *>(strm), level, method, windowBits, memLevel, strategy, version, stream_size);
}

int wrap_deflate(void *strm, int flush) {
    return deflate(static_cast<z_stream *>(strm), flush);
}

int wrap_deflateEnd(void *strm) {
    return deflateEnd(static_cast<z_stream *>(strm));
}

int wrap_deflateReset(void *strm) {
    return deflateReset(static_cast<z_stream *>(strm));
}

int wrap_deflateParams(void *strm, int level, int strategy) {
    return deflateParams(static_cast<z_stream *>(strm), level, strategy);
}

int wrap_deflateTune(void *strm, int good_length, int max_lazy, int nice_length, int max_chain) {
    return deflateTune(static_cast<z_stream *>(strm), good_length, max_lazy, nice_length, max_chain);
}

unsigned long wrap_deflateBound(void *strm, unsigned long sourceLen) {
    return deflateBound(static_cast<z_stream *>(strm), sourceLen);
}

int wrap_inflateInit_(void *strm, const char *version, int stream_size) {
    return inflateInit_(static_cast<z_stream *>(strm), version, stream_size);
}

int wrap_inflateInit2_(void *strm, int windowBits, const char *version, int stream_size) {
    return inflateInit2_(static_cast<z_stream *>(strm), windowBits, version, stream_size);
}

int wrap_inflate(void *strm, int flush) {
    return inflate(static_cast<z_stream *>(strm), flush);
}

int wrap_inflateEnd(void *strm) {
    return inflateEnd(static_cast<z_stream *>(strm));
}

int wrap_inflateReset(void *strm) {
    return inflateReset(static_cast<z_stream *>(strm));
}

void * wrap_gzopen(const char *path, const char *mode) {
    return gzopen(path, mode);
}

int wrap_gzread(void *file, void *buf, unsigned int len) {
    return gzread(static_cast<gzFile>(file), buf, len);
}

int wrap_gzwrite(void *file, const void *buf, unsigned int len) {
    return gzwrite(static_cast<gzFile>(file), buf, len);
}

int wrap_gzclose(void *file) {
    return gzclose(static_cast<gzFile>(file));
}

const char * wrap_gzerror(void *file, int *errnum) {
    return gzerror(static_cast<gzFile>(file), errnum);
}

int wrap_gzflush(void *file, int flush) {
    return gzflush(static_cast<gzFile>(file), flush);
}

int wrap_gzeof(void *file) {
    return gzeof(static_cast<gzFile>(file));
}

long wrap_gzseek(void *file, long offset, int whence) {
    return gzseek(static_cast<gzFile>(file), offset, whence);
}

int wrap_sqlite3_bind_blob(void *stmt, int i, const void *data, int n, void (*dtor)(void *)) {
    return sqlite3_bind_blob(static_cast<sqlite3_stmt *>(stmt), i, data, n, dtor);
}

int wrap_sqlite3_bind_double(void *stmt, int i, double v) {
    return sqlite3_bind_double(static_cast<sqlite3_stmt *>(stmt), i, v);
}

int wrap_sqlite3_bind_int(void *stmt, int i, int v) {
    return sqlite3_bind_int(static_cast<sqlite3_stmt *>(stmt), i, v);
}

int wrap_sqlite3_bind_int64(void *stmt, int i, long long v) {
    return sqlite3_bind_int64(static_cast<sqlite3_stmt *>(stmt), i, static_cast<sqlite3_int64>(v));
}

int wrap_sqlite3_bind_null(void *stmt, int i) {
    return sqlite3_bind_null(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_bind_parameter_index(void *stmt, const char *name) {
    return sqlite3_bind_parameter_index(static_cast<sqlite3_stmt *>(stmt), name);
}

int wrap_sqlite3_bind_text(void *stmt, int i, const char *text, int n, void (*dtor)(void *)) {
    return sqlite3_bind_text(static_cast<sqlite3_stmt *>(stmt), i, text, n, dtor);
}

int wrap_sqlite3_bind_text16(void *stmt, int i, const void *text, int n, void (*dtor)(void *)) {
    return sqlite3_bind_text16(static_cast<sqlite3_stmt *>(stmt), i, text, n, dtor);
}

int wrap_sqlite3_busy_timeout(void *db, int ms) {
    return sqlite3_busy_timeout(static_cast<sqlite3 *>(db), ms);
}

int wrap_sqlite3_changes(void *db) {
    return sqlite3_changes(static_cast<sqlite3 *>(db));
}

int wrap_sqlite3_clear_bindings(void *stmt) {
    return sqlite3_clear_bindings(static_cast<sqlite3_stmt *>(stmt));
}

int wrap_sqlite3_close(void *db) {
    return sqlite3_close(static_cast<sqlite3 *>(db));
}

int wrap_sqlite3_close_v2(void *db) {
    return sqlite3_close_v2(static_cast<sqlite3 *>(db));
}

const void * wrap_sqlite3_column_blob(void *stmt, int i) {
    return sqlite3_column_blob(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_column_bytes(void *stmt, int i) {
    return sqlite3_column_bytes(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_column_bytes16(void *stmt, int i) {
    return sqlite3_column_bytes16(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_column_count(void *stmt) {
    return sqlite3_column_count(static_cast<sqlite3_stmt *>(stmt));
}

double wrap_sqlite3_column_double(void *stmt, int i) {
    return sqlite3_column_double(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_column_int(void *stmt, int i) {
    return sqlite3_column_int(static_cast<sqlite3_stmt *>(stmt), i);
}

long long wrap_sqlite3_column_int64(void *stmt, int i) {
    return sqlite3_column_int64(static_cast<sqlite3_stmt *>(stmt), i);
}

const char * wrap_sqlite3_column_name(void *stmt, int i) {
    return sqlite3_column_name(static_cast<sqlite3_stmt *>(stmt), i);
}

const void * wrap_sqlite3_column_name16(void *stmt, int i) {
    return sqlite3_column_name16(static_cast<sqlite3_stmt *>(stmt), i);
}

const unsigned char * wrap_sqlite3_column_text(void *stmt, int i) {
    return sqlite3_column_text(static_cast<sqlite3_stmt *>(stmt), i);
}

const void * wrap_sqlite3_column_text16(void *stmt, int i) {
    return sqlite3_column_text16(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_column_type(void *stmt, int i) {
    return sqlite3_column_type(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_create_module(void *db, const char *name, const void *mod, void *client_data) {
    return sqlite3_create_module(static_cast<sqlite3 *>(db), name, static_cast<const sqlite3_module *>(mod), client_data);
}

const char * wrap_sqlite3_db_filename(void *db, const char *zDbName) {
    return sqlite3_db_filename(static_cast<sqlite3 *>(db), zDbName);
}

void * wrap_sqlite3_db_handle(void *stmt) {
    return sqlite3_db_handle(static_cast<sqlite3_stmt *>(stmt));
}

int wrap_sqlite3_db_readonly(void *db, const char *name) {
    return sqlite3_db_readonly(static_cast<sqlite3 *>(db), name);
}

int wrap_sqlite3_declare_vtab(void *db, const char *sql) {
    return sqlite3_declare_vtab(static_cast<sqlite3 *>(db), sql);
}

const char * wrap_sqlite3_errmsg(void *db) {
    return sqlite3_errmsg(static_cast<sqlite3 *>(db));
}

const void * wrap_sqlite3_errmsg16(void *db) {
    return sqlite3_errmsg16(static_cast<sqlite3 *>(db));
}

int wrap_sqlite3_exec(void *db, const char *sql, int (*cb)(void *, int, char **, char **), void *arg, char **errmsg) {
    return sqlite3_exec(static_cast<sqlite3 *>(db), sql, cb, arg, errmsg);
}

int wrap_sqlite3_extended_errcode(void *db) {
    return sqlite3_extended_errcode(static_cast<sqlite3 *>(db));
}

int wrap_sqlite3_extended_result_codes(void *db, int onoff) {
    return sqlite3_extended_result_codes(static_cast<sqlite3 *>(db), onoff);
}

int wrap_sqlite3_file_control(void *db, const char *db_name, int op, void *arg) {
    return sqlite3_file_control(static_cast<sqlite3 *>(db), db_name, op, arg);
}

int wrap_sqlite3_finalize(void *stmt) {
    return sqlite3_finalize(static_cast<sqlite3_stmt *>(stmt));
}

void wrap_sqlite3_free(void *p) {
    sqlite3_free(p);
}

int wrap_sqlite3_initialize() {
    return sqlite3_initialize();
}

long long wrap_sqlite3_last_insert_rowid(void *db) {
    return sqlite3_last_insert_rowid(static_cast<sqlite3 *>(db));
}

void * wrap_sqlite3_malloc(int n) {
    return sqlite3_malloc(n);
}

int wrap_sqlite3_open16(const void *filename, void *ppDb) {
    return sqlite3_open16(filename, static_cast<sqlite3 **>(ppDb));
}

int wrap_sqlite3_open_v2(const char *filename, void *ppDb, int flags, const char *vfs) {
    return sqlite3_open_v2(filename, static_cast<sqlite3 **>(ppDb), flags, vfs);
}

int wrap_sqlite3_prepare16_v2(void *db, const void *sql, int nByte, void *ppStmt, const void **pzTail) {
    return sqlite3_prepare16_v2(static_cast<sqlite3 *>(db), sql, nByte, static_cast<sqlite3_stmt **>(ppStmt), pzTail);
}

int wrap_sqlite3_prepare_v2(void *db, const char *sql, int nByte, void *ppStmt, const char **pzTail) {
    return sqlite3_prepare_v2(static_cast<sqlite3 *>(db), sql, nByte, static_cast<sqlite3_stmt **>(ppStmt), pzTail);
}

void * wrap_sqlite3_profile(void *db, void (*cb)(void *, const char *, unsigned long long), void *ctx) {
    return sqlite3_profile(static_cast<sqlite3 *>(db), reinterpret_cast<void (*)(void *, const char *, sqlite3_uint64)>(cb), ctx);
}

int wrap_sqlite3_reset(void *stmt) {
    return sqlite3_reset(static_cast<sqlite3_stmt *>(stmt));
}

const char * wrap_sqlite3_sql(void *stmt) {
    return sqlite3_sql(static_cast<sqlite3_stmt *>(stmt));
}

int wrap_sqlite3_step(void *stmt) {
    return sqlite3_step(static_cast<sqlite3_stmt *>(stmt));
}

void * wrap_sqlite3_trace(void *db, void (*cb)(void *, const char *), void *ctx) {
    return sqlite3_trace(static_cast<sqlite3 *>(db), cb, ctx);
}

int wrap_sqlite3_value_int(void *val) {
    return sqlite3_value_int(static_cast<sqlite3_value *>(val));
}

const unsigned char * wrap_sqlite3_value_text(void *val) {
    return sqlite3_value_text(static_cast<sqlite3_value *>(val));
}

int wrap_sqlite3_value_type(void *val) {
    return sqlite3_value_type(static_cast<sqlite3_value *>(val));
}

int wrap_sqlite3_open(const char *filename, void *ppDb) {
    return sqlite3_open(filename, static_cast<sqlite3 **>(ppDb));
}

int wrap_sqlite3_errcode(void *db) {
    return sqlite3_errcode(static_cast<sqlite3 *>(db));
}

const char * wrap_sqlite3_errstr(int code) {
    return sqlite3_errstr(code);
}

int wrap_sqlite3_prepare(void *db, const char *sql, int nByte, void *ppStmt, const char **pzTail) {
    return sqlite3_prepare(static_cast<sqlite3 *>(db), sql, nByte, static_cast<sqlite3_stmt **>(ppStmt), pzTail);
}

int wrap_sqlite3_prepare_v3(void *db, const char *sql, int nByte, unsigned int flags, void *ppStmt, const char **pzTail) {
    return sqlite3_prepare_v3(static_cast<sqlite3 *>(db), sql, nByte, flags, static_cast<sqlite3_stmt **>(ppStmt), pzTail);
}

int wrap_sqlite3_bind_parameter_count(void *stmt) {
    return sqlite3_bind_parameter_count(static_cast<sqlite3_stmt *>(stmt));
}

const char * wrap_sqlite3_bind_parameter_name(void *stmt, int i) {
    return sqlite3_bind_parameter_name(static_cast<sqlite3_stmt *>(stmt), i);
}

int wrap_sqlite3_total_changes(void *db) {
    return sqlite3_total_changes(static_cast<sqlite3 *>(db));
}

void * wrap_sqlite3_malloc64(unsigned long long n) {
    return sqlite3_malloc64(static_cast<sqlite3_uint64>(n));
}

void * wrap_sqlite3_realloc(void *p, int n) {
    return sqlite3_realloc(p, n);
}

void * wrap_sqlite3_realloc64(void *p, unsigned long long n) {
    return sqlite3_realloc64(p, static_cast<sqlite3_uint64>(n));
}

int wrap_sqlite3_keyword_count() {
    return sqlite3_keyword_count();
}

int wrap_sqlite3_keyword_name(int n, const char **pzName, int *pnLen) {
    return sqlite3_keyword_name(n, pzName, pnLen);
}

const char * wrap_sqlite3_libversion() {
    return sqlite3_libversion();
}

int wrap_sqlite3_libversion_number() {
    return sqlite3_libversion_number();
}

const char * wrap_sqlite3_sourceid() {
    return sqlite3_sourceid();
}

int wrap_sqlite3_get_autocommit(void *db) {
    return sqlite3_get_autocommit(static_cast<sqlite3 *>(db));
}

int wrap_sqlite3_limit(void *db, int id, int newVal) {
    return sqlite3_limit(static_cast<sqlite3 *>(db), id, newVal);
}

int wrap_sqlite3_stmt_readonly(void *stmt) {
    return sqlite3_stmt_readonly(static_cast<sqlite3_stmt *>(stmt));
}

int wrap_sqlite3_stmt_busy(void *stmt) {
    return sqlite3_stmt_busy(static_cast<sqlite3_stmt *>(stmt));
}

void * wrap_sqlite3_next_stmt(void *db, void *stmt) {
    return sqlite3_next_stmt(static_cast<sqlite3 *>(db), static_cast<sqlite3_stmt *>(stmt));
}

int wrap_sqlite3_create_function(void *db, const char *name, int nArg, int eTextRep, void *app, void (*xFunc)(void *, int, void **), void (*xStep)(void *, int, void **), void (*xFinal)(void *)) {
    return sqlite3_create_function(static_cast<sqlite3 *>(db), name, nArg, eTextRep, app, reinterpret_cast<void (*)(sqlite3_context *, int, sqlite3_value **)>(xFunc), reinterpret_cast<void (*)(sqlite3_context *, int, sqlite3_value **)>(xStep), reinterpret_cast<void (*)(sqlite3_context *)>(xFinal));
}

void wrap_sqlite3_result_int(void *ctx, int v) {
    sqlite3_result_int(static_cast<sqlite3_context *>(ctx), v);
}

void wrap_sqlite3_result_int64(void *ctx, long long v) {
    sqlite3_result_int64(static_cast<sqlite3_context *>(ctx), static_cast<sqlite3_int64>(v));
}

void wrap_sqlite3_result_text(void *ctx, const char *text, int n, void (*dtor)(void *)) {
    sqlite3_result_text(static_cast<sqlite3_context *>(ctx), text, n, dtor);
}

void wrap_sqlite3_result_null(void *ctx) {
    sqlite3_result_null(static_cast<sqlite3_context *>(ctx));
}

long long wrap_sqlite3_value_int64(void *val) {
    return sqlite3_value_int64(static_cast<sqlite3_value *>(val));
}

double wrap_sqlite3_value_double(void *val) {
    return sqlite3_value_double(static_cast<sqlite3_value *>(val));
}

int wrap_sqlite3_value_bytes(void *val) {
    return sqlite3_value_bytes(static_cast<sqlite3_value *>(val));
}

void wrap_xmlInitParser() {
    ensure_xml_security();
}

void * wrap_xmlReadMemory(const char *buffer, int size, const char *filename, const char *encoding, int options) {
    ensure_xml_security();
        return xmlReadMemory(buffer, size, filename, encoding, options | XML_PARSE_NONET);
}

void * wrap_xmlReadFile(const char *url, const char *encoding, int options) {
    ensure_xml_security();
    if (is_remote_scheme(url)) return NULL;
    const char *prev_url = t_main_doc_url;
    int prev_budget = t_main_doc_budget;
    t_main_doc_url = url;
    t_main_doc_budget = 1;
    void *doc = xmlReadFile(url, encoding, options | XML_PARSE_NONET);
    t_main_doc_url = prev_url;
    t_main_doc_budget = prev_budget;
    return doc;
}

void * wrap_xmlReadDoc(const unsigned char *cur, const char *url, const char *encoding, int options) {
    ensure_xml_security();
        return xmlReadDoc(cur, url, encoding, options | XML_PARSE_NONET);
}

void * wrap_xmlParseMemory(const char *buffer, int size) {
    ensure_xml_security();
        return xmlReadMemory(buffer, size, NULL, NULL, XML_PARSE_NONET);
}

void wrap_xmlFree(void *p) {
#ifdef xmlFree
#undef xmlFree
#endif
    xmlFreeFunc f = xmlFree;
        if (f && p) f(p);
}

void wrap_xmlFreeDoc(void *doc) {
    xmlFreeDoc(static_cast<xmlDoc *>(doc));
}

void * wrap_xmlDocGetRootElement(const void *doc) {
    return xmlDocGetRootElement(static_cast<const xmlDoc *>(doc));
}

const void * wrap_xmlGetLastError() {
    return xmlGetLastError();
}

void wrap_xmlFreeParserCtxt(void *ctxt) {
    xmlFreeParserCtxt(static_cast<xmlParserCtxt *>(ctxt));
}

void wrap_xmlFreeNode(void *node) {
    xmlFreeNode(static_cast<xmlNode *>(node));
}

void wrap_xmlFreeParserInputBuffer(void *in) {
    xmlFreeParserInputBuffer(static_cast<xmlParserInputBuffer *>(in));
}

void wrap_xmlFreeTextReader(void *reader) {
    xmlFreeTextReader(static_cast<xmlTextReader *>(reader));
}

void * wrap_xmlGetNsList(const void *doc, const void *node) {
    return xmlGetNsList(static_cast<const xmlDoc *>(doc), static_cast<const xmlNode *>(node));
}

void * wrap_xmlNewParserCtxt() {
    ensure_xml_security();
        xmlParserCtxt *c = xmlNewParserCtxt();
        if (c) xmlCtxtUseOptions(c, XML_PARSE_NONET);
        return c;
}

void * wrap_xmlNewTextReader(void *input, const char *uri) {
    ensure_xml_security();
        return xmlNewTextReader(static_cast<xmlParserInputBuffer *>(input), uri);
}

void * wrap_xmlNewTextReaderFilename(const char *uri) {
    ensure_xml_security();
    if (is_remote_scheme(uri)) return NULL;
    const char *prev_url = t_main_doc_url;
    int prev_budget = t_main_doc_budget;
    t_main_doc_url = uri;
    t_main_doc_budget = 1;
    void *reader = xmlNewTextReaderFilename(uri);
    t_main_doc_url = prev_url;
    t_main_doc_budget = prev_budget;
    return reader;
}

void wrap_xmlNodeDumpOutput(void *buf, void *doc, void *cur, int level, int format, const char *encoding) {
    xmlNodeDumpOutput(static_cast<xmlOutputBuffer *>(buf), static_cast<xmlDoc *>(doc), static_cast<xmlNode *>(cur), level, format, encoding);
}

int wrap_xmlNodeIsText(const void *node) {
    return xmlNodeIsText(static_cast<const xmlNode *>(node));
}

void * wrap_xmlNodeListGetString(void *doc, const void *list, int inLine) {
    return xmlNodeListGetString(static_cast<xmlDoc *>(doc), static_cast<const xmlNode *>(list), inLine);
}

int wrap_xmlOutputBufferClose(void *out) {
    return xmlOutputBufferClose(static_cast<xmlOutputBuffer *>(out));
}

int wrap_xmlParseChunk(void *ctxt, const char *chunk, int size, int terminate) {
    ensure_xml_security();
        return xmlParseChunk(static_cast<xmlParserCtxt *>(ctxt), chunk, size, terminate);
}

void * wrap_xmlParserInputBufferCreateMem(const char *mem, int size, int enc) {
    return xmlParserInputBufferCreateMem(mem, size, static_cast<xmlCharEncoding>(enc));
}

void wrap_xmlRegFreeRegexp(void *re) {
    xmlRegFreeRegexp(static_cast<xmlRegexp *>(re));
}

void * wrap_xmlRegexpCompile(const unsigned char *regexp) {
    return xmlRegexpCompile(regexp);
}

int wrap_xmlRegexpExec(void *re, const unsigned char *value) {
    return xmlRegexpExec(static_cast<xmlRegexp *>(re), value);
}

void wrap_xmlSAX2InitDefaultSAXHandler(void *hdlr, int warning) {
    xmlSAX2InitDefaultSAXHandler(static_cast<xmlSAXHandler *>(hdlr), warning);
}

int wrap_xmlSAXUserParseMemory(void *sax, void *user_data, const char *buffer, int size) {
    ensure_xml_security();
        return xmlSAXUserParseMemory(static_cast<xmlSAXHandler *>(sax), user_data, buffer, size);
}

void wrap_xmlSetStructuredErrorFunc(void *ctx, void (*handler)(void *, const void *)) {
    xmlSetStructuredErrorFunc(ctx, reinterpret_cast<xmlStructuredErrorFunc>(handler));
}

void wrap_xmlStopParser(void *ctxt) {
    xmlStopParser(static_cast<xmlParserCtxt *>(ctxt));
}

const unsigned char * wrap_xmlStrchr(const unsigned char *str, unsigned char val) {
    return xmlStrchr(str, val);
}

void * wrap_xmlStringDecodeEntities(void *ctxt, const unsigned char *str, int what, unsigned char end, unsigned char end2, unsigned char end3) {
    ensure_xml_security();
        return xmlStringDecodeEntities(static_cast<xmlParserCtxt *>(ctxt), str, what, end, end2, end3);
}

int wrap_xmlStrlen(const unsigned char *str) {
    return xmlStrlen(str);
}

int wrap_xmlSubstituteEntitiesDefault(int val) {
    ensure_xml_security();
        return xmlSubstituteEntitiesDefault(val);
}

const unsigned char * wrap_xmlTextReaderConstName(void *reader) {
    return xmlTextReaderConstName(static_cast<xmlTextReader *>(reader));
}

const unsigned char * wrap_xmlTextReaderConstValue(void *reader) {
    return xmlTextReaderConstValue(static_cast<xmlTextReader *>(reader));
}

void * wrap_xmlTextReaderCurrentNode(void *reader) {
    return xmlTextReaderCurrentNode(static_cast<xmlTextReader *>(reader));
}

void * wrap_xmlTextReaderGetAttribute(void *reader, const unsigned char *name) {
    return xmlTextReaderGetAttribute(static_cast<xmlTextReader *>(reader), name);
}

int wrap_xmlTextReaderHasAttributes(void *reader) {
    return xmlTextReaderHasAttributes(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderIsEmptyElement(void *reader) {
    return xmlTextReaderIsEmptyElement(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderMoveToFirstAttribute(void *reader) {
    return xmlTextReaderMoveToFirstAttribute(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderMoveToNextAttribute(void *reader) {
    return xmlTextReaderMoveToNextAttribute(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderNext(void *reader) {
    return xmlTextReaderNext(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderNodeType(void *reader) {
    return xmlTextReaderNodeType(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderRead(void *reader) {
    return xmlTextReaderRead(static_cast<xmlTextReader *>(reader));
}

int wrap_xmlTextReaderSetup(void *reader, void *input, const char *url, const char *encoding, int options) {
    ensure_xml_security();
        return xmlTextReaderSetup(static_cast<xmlTextReader *>(reader), static_cast<xmlParserInputBuffer *>(input), url, encoding, options | XML_PARSE_NONET);
}

void * wrap_xmlXPathEvalExpression(const unsigned char *str, void *ctxt) {
    ensure_xml_security();
        return xmlXPathEvalExpression(str, static_cast<xmlXPathContext *>(ctxt));
}

void wrap_xmlXPathFreeContext(void *ctxt) {
    xmlXPathFreeContext(static_cast<xmlXPathContext *>(ctxt));
}

void wrap_xmlXPathFreeObject(void *obj) {
    xmlXPathFreeObject(static_cast<xmlXPathObject *>(obj));
}

void * wrap_xmlXPathNewContext(void *doc) {
    ensure_xml_security();
        return xmlXPathNewContext(static_cast<xmlDoc *>(doc));
}

int wrap_xmlXPathRegisterNs(void *ctxt, const unsigned char *prefix, const unsigned char *ns_uri) {
    return xmlXPathRegisterNs(static_cast<xmlXPathContext *>(ctxt), prefix, ns_uri);
}

void * wrap_xmlAllocOutputBuffer(void *encoder) {
    return xmlAllocOutputBuffer(static_cast<xmlCharEncodingHandlerPtr>(encoder));
}

void * wrap_xmlBufContent(const void *buf) {
    return xmlBufContent(static_cast<const xmlBuf *>(buf));
}

unsigned long wrap_xmlBufUse(void *buf) {
    return xmlBufUse(static_cast<xmlBuf *>(buf));
}

void * wrap_xmlBuildQName(const unsigned char *ncname, const unsigned char *prefix, unsigned char *memory, int len) {
    return xmlBuildQName(ncname, prefix, memory, len);
}

void wrap_xmlCheckVersion(int version) {
    xmlCheckVersion(version);
}

void * wrap_xmlCopyNode(void *node, int recursive) {
    return xmlCopyNode(static_cast<xmlNode *>(node), recursive);
}

void * wrap_xmlCreatePushParserCtxt(void *sax, void *user_data, const char *chunk, int size, const char *filename) {
    ensure_xml_security();
        xmlParserCtxt *c = xmlCreatePushParserCtxt(static_cast<xmlSAXHandler *>(sax), user_data, chunk, size, filename);
        if (c) xmlCtxtUseOptions(c, XML_PARSE_NONET);
        return c;
}

int wrap_xmlCtxtUseOptions(void *ctxt, int options) {
    ensure_xml_security();
        return xmlCtxtUseOptions(static_cast<xmlParserCtxt *>(ctxt), options | XML_PARSE_NONET);
}

void * wrap_xmlEncodeSpecialChars(const void *doc, const unsigned char *input) {
    return xmlEncodeSpecialChars(static_cast<const xmlDoc *>(doc), input);
}

void * wrap_xmlNodeGetContent(const void *cur) {
    return xmlNodeGetContent(static_cast<const xmlNode *>(cur));
}

void * wrap_xmlGetProp(const void *node, const unsigned char *name) {
    return xmlGetProp(static_cast<const xmlNode *>(node), name);
}

void * wrap_xmlGetNsProp(const void *node, const unsigned char *name, const unsigned char *nameSpace) {
    return xmlGetNsProp(static_cast<const xmlNode *>(node), name, nameSpace);
}

void * wrap_xmlSetProp(void *node, const unsigned char *name, const unsigned char *value) {
    return xmlSetProp(static_cast<xmlNode *>(node), name, value);
}

void * wrap_xmlNewProp(void *node, const unsigned char *name, const unsigned char *value) {
    return xmlNewProp(static_cast<xmlNode *>(node), name, value);
}

void * wrap_xmlNewNs(void *node, const unsigned char *href, const unsigned char *prefix) {
    return xmlNewNs(static_cast<xmlNode *>(node), href, prefix);
}

void wrap_xmlSetNs(void *node, void *ns) {
    xmlSetNs(static_cast<xmlNode *>(node), static_cast<xmlNs *>(ns));
}

void * wrap_xmlFirstElementChild(void *parent) {
    return xmlFirstElementChild(static_cast<xmlNode *>(parent));
}

void * wrap_xmlNextElementSibling(void *node) {
    return xmlNextElementSibling(static_cast<xmlNode *>(node));
}

unsigned long wrap_xmlChildElementCount(void *parent) {
    return xmlChildElementCount(static_cast<xmlNode *>(parent));
}

int wrap_xmlStrcmp(const unsigned char *str1, const unsigned char *str2) {
    return xmlStrcmp(str1, str2);
}

void * wrap_xmlStrdup(const unsigned char *cur) {
    return xmlStrdup(cur);
}

void * wrap_xmlStrndup(const unsigned char *cur, int len) {
    return xmlStrndup(cur, len);
}

int wrap_xmlStrEqual(const unsigned char *str1, const unsigned char *str2) {
    return xmlStrEqual(str1, str2);
}

void * wrap_xmlBufferCreate() {
    return xmlBufferCreate();
}

void wrap_xmlBufferFree(void *buf) {
    xmlBufferFree(static_cast<xmlBufferPtr>(buf));
}

const unsigned char * wrap_xmlBufferContent(const void *buf) {
    return xmlBufferContent(static_cast<const xmlBuffer *>(buf));
}

int wrap_xmlBufferLength(const void *buf) {
    return xmlBufferLength(static_cast<const xmlBuffer *>(buf));
}

int wrap_xmlNodeDump(void *buf, void *doc, void *cur, int level, int format) {
    return xmlNodeDump(static_cast<xmlBufferPtr>(buf), static_cast<xmlDoc *>(doc), static_cast<xmlNode *>(cur), level, format);
}

void wrap_xmlDocDumpMemory(void *doc, void *mem, void *size) {
    xmlDocDumpMemory(static_cast<xmlDocPtr>(doc), static_cast<xmlChar **>(mem), static_cast<int *>(size));
}

void wrap_xmlDocDumpMemoryEnc(void *doc, void *mem, void *size, const char *encoding) {
    xmlDocDumpMemoryEnc(static_cast<xmlDocPtr>(doc), static_cast<xmlChar **>(mem), static_cast<int *>(size), encoding);
}

void * wrap_xmlNewDoc(const unsigned char *version) {
    return xmlNewDoc(version);
}

void * wrap_xmlNewNode(void *ns, const unsigned char *name) {
    return xmlNewNode(static_cast<xmlNs *>(ns), name);
}

void * wrap_xmlNewChild(void *parent, void *ns, const unsigned char *name, const unsigned char *content) {
    return xmlNewChild(static_cast<xmlNode *>(parent), static_cast<xmlNs *>(ns), name, content);
}

} // namespace guest_commonlibs
