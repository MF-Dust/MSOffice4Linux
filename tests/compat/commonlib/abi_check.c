// Host ABI probe run by run.sh (compiled natively against host zlib/SQLite/libxml2).
// Prints sizes, field offsets, versions and enum/constant values that
// check_sdk_abi.py compares against the macOS SDK headers using LP64 ctypes models.
#include <stdio.h>
#include <stddef.h>
#include <zlib.h>
#include <sqlite3.h>
#include <libxml/parser.h>
#include <libxml/parserInternals.h>
#include <libxml/tree.h>
#include <libxml/xmlerror.h>
#include <libxml/xmlIO.h>
#include <libxml/xmlreader.h>
#include <libxml/xpath.h>
#include <libxml/SAX2.h>
#include <libxml/xmlversion.h>

#ifndef DEF_MEM_LEVEL
#define DEF_MEM_LEVEL 8
#endif

#define P_OFF(s, f) printf("OFF %s %s %zu\n", #s, #f, offsetof(s, f))
#define P_SZ(s) printf("SIZE %s %zu\n", #s, sizeof(s))
#define P_CONST(name) printf("CONST %s %d\n", #name, (int)(name))

int main(void) {
    P_SZ(z_stream);
    P_OFF(z_stream, next_in); P_OFF(z_stream, avail_in); P_OFF(z_stream, total_in);
    P_OFF(z_stream, next_out); P_OFF(z_stream, avail_out); P_OFF(z_stream, total_out);
    P_OFF(z_stream, msg); P_OFF(z_stream, state); P_OFF(z_stream, zalloc); P_OFF(z_stream, zfree);
    P_OFF(z_stream, opaque); P_OFF(z_stream, data_type); P_OFF(z_stream, adler); P_OFF(z_stream, reserved);
    printf("ZLIB %s %s 0x%x\n", ZLIB_VERSION, zlibVersion(), (unsigned)ZLIB_VERNUM);

    // Verify host zlib-ng accepts the macOS SDK's ZLIB_VERSION string ("1.2.12").
    z_stream zs;
    unsigned char *raw = (unsigned char *)&zs;
    for (size_t i = 0; i < sizeof(zs); ++i) raw[i] = 0;
    int rc = deflateInit_(&zs, 6, "1.2.12", (int)sizeof(z_stream));
    if (rc == Z_OK) deflateEnd(&zs);
    printf("ZDEF_SDK_INIT %d\n", rc);

    z_stream zi;
    unsigned char *rawi = (unsigned char *)&zi;
    for (size_t i = 0; i < sizeof(zi); ++i) rawi[i] = 0;
    int rci = inflateInit2_(&zi, 15 + 32, (const char *)zlibVersion(), (int)sizeof(zi));
    if (rci == Z_OK) inflateEnd(&zi);
    printf("ZINFLATE_HOST_INIT %d\n", rci);

    P_CONST(Z_OK); P_CONST(Z_STREAM_END); P_CONST(Z_NEED_DICT);
    P_CONST(Z_ERRNO); P_CONST(Z_STREAM_ERROR); P_CONST(Z_DATA_ERROR);
    P_CONST(Z_MEM_ERROR); P_CONST(Z_BUF_ERROR); P_CONST(Z_VERSION_ERROR);
    P_CONST(Z_NO_FLUSH); P_CONST(Z_PARTIAL_FLUSH); P_CONST(Z_SYNC_FLUSH);
    P_CONST(Z_FULL_FLUSH); P_CONST(Z_FINISH); P_CONST(Z_DEFAULT_COMPRESSION);
    P_CONST(Z_DEFAULT_STRATEGY); P_CONST(Z_DEFLATED); P_CONST(MAX_WBITS);
   

    printf("SQLITE_THREADSAFE %d\n", sqlite3_threadsafe());
    printf("SQLITE_VER %s %d\n", sqlite3_libversion(), sqlite3_libversion_number());
    P_CONST(SQLITE_OK); P_CONST(SQLITE_ERROR); P_CONST(SQLITE_BUSY); P_CONST(SQLITE_NOMEM); P_CONST(SQLITE_CONSTRAINT);
    P_CONST(SQLITE_NOTFOUND); P_CONST(SQLITE_MISUSE); P_CONST(SQLITE_ROW); P_CONST(SQLITE_DONE);
    P_CONST(SQLITE_INTEGER); P_CONST(SQLITE_FLOAT); P_CONST(SQLITE_TEXT); P_CONST(SQLITE_BLOB); P_CONST(SQLITE_NULL);
    P_CONST(SQLITE_OPEN_READONLY); P_CONST(SQLITE_OPEN_READWRITE); P_CONST(SQLITE_OPEN_CREATE); P_CONST(SQLITE_OPEN_FULLMUTEX);
    P_CONST(SQLITE_UTF8); P_CONST(SQLITE_UTF16); P_CONST(SQLITE_UTF16LE); P_CONST(SQLITE_UTF16BE);

    printf("XMLVER %d\n", LIBXML_VERSION);
    P_SZ(xmlNs); P_OFF(xmlNs, next); P_OFF(xmlNs, type); P_OFF(xmlNs, href); P_OFF(xmlNs, prefix);
    P_OFF(xmlNs, _private); P_OFF(xmlNs, context);

    P_SZ(xmlNode); P_OFF(xmlNode, _private); P_OFF(xmlNode, type); P_OFF(xmlNode, name);
    P_OFF(xmlNode, children); P_OFF(xmlNode, last); P_OFF(xmlNode, parent); P_OFF(xmlNode, next);
    P_OFF(xmlNode, prev); P_OFF(xmlNode, doc); P_OFF(xmlNode, ns); P_OFF(xmlNode, content);
    P_OFF(xmlNode, properties); P_OFF(xmlNode, nsDef); P_OFF(xmlNode, psvi); P_OFF(xmlNode, line); P_OFF(xmlNode, extra);

    P_SZ(xmlAttr); P_OFF(xmlAttr, _private); P_OFF(xmlAttr, type); P_OFF(xmlAttr, name);
    P_OFF(xmlAttr, children); P_OFF(xmlAttr, last); P_OFF(xmlAttr, parent); P_OFF(xmlAttr, next);
    P_OFF(xmlAttr, prev); P_OFF(xmlAttr, doc); P_OFF(xmlAttr, ns); P_OFF(xmlAttr, atype); P_OFF(xmlAttr, psvi);

    P_SZ(xmlDoc); P_OFF(xmlDoc, _private); P_OFF(xmlDoc, type); P_OFF(xmlDoc, name);
    P_OFF(xmlDoc, children); P_OFF(xmlDoc, last); P_OFF(xmlDoc, parent); P_OFF(xmlDoc, next);
    P_OFF(xmlDoc, prev); P_OFF(xmlDoc, doc); P_OFF(xmlDoc, compression); P_OFF(xmlDoc, standalone);
    P_OFF(xmlDoc, intSubset); P_OFF(xmlDoc, extSubset); P_OFF(xmlDoc, oldNs); P_OFF(xmlDoc, version);
    P_OFF(xmlDoc, encoding); P_OFF(xmlDoc, ids); P_OFF(xmlDoc, refs); P_OFF(xmlDoc, URL);
    P_OFF(xmlDoc, charset); P_OFF(xmlDoc, dict); P_OFF(xmlDoc, psvi); P_OFF(xmlDoc, parseFlags); P_OFF(xmlDoc, properties);

    P_SZ(xmlError); P_OFF(xmlError, domain); P_OFF(xmlError, code); P_OFF(xmlError, message);
    P_OFF(xmlError, level); P_OFF(xmlError, file); P_OFF(xmlError, line); P_OFF(xmlError, str1);
    P_OFF(xmlError, str2); P_OFF(xmlError, str3); P_OFF(xmlError, int1); P_OFF(xmlError, int2);
    P_OFF(xmlError, ctxt); P_OFF(xmlError, node);

    P_SZ(xmlSAXHandler);
    P_OFF(xmlSAXHandler, internalSubset);
    P_OFF(xmlSAXHandler, isStandalone);
    P_OFF(xmlSAXHandler, hasInternalSubset);
    P_OFF(xmlSAXHandler, hasExternalSubset);
    P_OFF(xmlSAXHandler, resolveEntity);
    P_OFF(xmlSAXHandler, getEntity);
    P_OFF(xmlSAXHandler, entityDecl);
    P_OFF(xmlSAXHandler, notationDecl);
    P_OFF(xmlSAXHandler, attributeDecl);
    P_OFF(xmlSAXHandler, elementDecl);
    P_OFF(xmlSAXHandler, unparsedEntityDecl);
    P_OFF(xmlSAXHandler, setDocumentLocator);
    P_OFF(xmlSAXHandler, startDocument);
    P_OFF(xmlSAXHandler, endDocument);
    P_OFF(xmlSAXHandler, startElement);
    P_OFF(xmlSAXHandler, endElement);
    P_OFF(xmlSAXHandler, reference);
    P_OFF(xmlSAXHandler, characters);
    P_OFF(xmlSAXHandler, ignorableWhitespace);
    P_OFF(xmlSAXHandler, processingInstruction);
    P_OFF(xmlSAXHandler, comment);
    P_OFF(xmlSAXHandler, warning);
    P_OFF(xmlSAXHandler, error);
    P_OFF(xmlSAXHandler, fatalError);
    P_OFF(xmlSAXHandler, getParameterEntity);
    P_OFF(xmlSAXHandler, cdataBlock);
    P_OFF(xmlSAXHandler, externalSubset);
    P_OFF(xmlSAXHandler, initialized);
    P_OFF(xmlSAXHandler, _private);
    P_OFF(xmlSAXHandler, startElementNs);
    P_OFF(xmlSAXHandler, endElementNs);
    P_OFF(xmlSAXHandler, serror);

    P_SZ(xmlXPathObject); P_OFF(xmlXPathObject, type); P_OFF(xmlXPathObject, nodesetval);
    P_OFF(xmlXPathObject, boolval); P_OFF(xmlXPathObject, floatval); P_OFF(xmlXPathObject, stringval); P_OFF(xmlXPathObject, user); P_OFF(xmlXPathObject, index); P_OFF(xmlXPathObject, user2); P_OFF(xmlXPathObject, index2);
    P_SZ(xmlNodeSet); P_OFF(xmlNodeSet, nodeNr); P_OFF(xmlNodeSet, nodeMax); P_OFF(xmlNodeSet, nodeTab);

    P_CONST(XML_ELEMENT_NODE); P_CONST(XML_ATTRIBUTE_NODE);
    P_CONST(XML_TEXT_NODE); P_CONST(XML_ENTITY_REF_NODE);
    P_CONST(XML_NAMESPACE_DECL); P_CONST(XML_DOCUMENT_NODE);
    P_CONST(XML_PARSE_NONET); P_CONST(XML_PARSE_NOENT);
    P_CONST(XML_PARSE_NOERROR); P_CONST(XML_PARSE_NOWARNING);
    P_CONST(XML_PARSE_DTDLOAD); P_CONST(XML_PARSE_NODICT);
    P_CONST(XML_CHAR_ENCODING_UTF8);
    P_CONST(XML_READER_TYPE_ELEMENT); P_CONST(XML_READER_TYPE_TEXT);
    P_CONST(XML_READER_TYPE_END_ELEMENT);
    P_CONST(XPATH_NODESET); P_CONST(XML_SUBSTITUTE_REF);
    printf("ABI_PROBE_DONE\n");
    return 0;
}
