// Minimal libxml2 ABI declarations matching the macOS SDK (libxml2 2.9.4 headers)
// on x86_64 LP64. Offsets and sizes are verified against the host headers.
#ifndef COMMONLIB_MIN_XML2_H
#define COMMONLIB_MIN_XML2_H

#ifndef offsetof
#define offsetof(t, m) __builtin_offsetof(t, m)
#endif

typedef unsigned char xmlChar;

typedef struct _xmlNode xmlNode;
typedef struct _xmlDoc xmlDoc;
typedef struct _xmlAttr xmlAttr;
typedef struct _xmlNs xmlNs;

typedef struct _xmlNs {
    xmlNs *next;
    int type;                // XML_NAMESPACE_DECL (18)
    const xmlChar *href;
    const xmlChar *prefix;
    void *_private;
    xmlDoc *context;
} xmlNs;

typedef struct _xmlNode {
    void *_private;
    int type;
    const xmlChar *name;
    xmlNode *children;
    xmlNode *last;
    xmlNode *parent;
    xmlNode *next;
    xmlNode *prev;
    xmlDoc *doc;
    xmlNs *ns;
    xmlChar *content;
    xmlAttr *properties;
    xmlNs *nsDef;
    void *psvi;
    unsigned short line;
    unsigned short extra;
} xmlNode;

// All 12 SDK xmlAttr fields (offsets 0..95). Host libxml2 >= 2.12 appends a
// trailing field at offset 96; guests only read fields up to offset 95 on
// host-allocated xmlAttr objects and never allocate xmlAttr by value.
typedef struct _xmlAttr {
    void *_private;
    int type;
    const xmlChar *name;
    xmlNode *children;
    xmlNode *last;
    xmlNode *parent;
    xmlAttr *next;
    xmlAttr *prev;
    xmlDoc *doc;
    xmlNs *ns;
    int atype;
    void *psvi;
} xmlAttr;

typedef struct _xmlDoc {
    void *_private;
    int type;
    char *name;
    xmlNode *children;
    xmlNode *last;
    xmlNode *parent;
    xmlNode *next;
    xmlNode *prev;
    xmlDoc *doc;
    int compression;
    int standalone;
    void *intSubset;
    void *extSubset;
    xmlNs *oldNs;
    const xmlChar *version;
    const xmlChar *encoding;
    void *ids;
    void *refs;
    const xmlChar *URL;
    int charset;
    void *dict;
    void *psvi;
    int parseFlags;
    int properties;
} xmlDoc;

typedef struct _xmlError {
    int domain;
    int code;
    char *message;
    int level;
    char *file;
    int line;
    char *str1;
    char *str2;
    char *str3;
    int int1;
    int int2;
    void *ctxt;
    void *node;
} xmlError;

_Static_assert(sizeof(xmlNs) == 48, "xmlNs size");
_Static_assert(offsetof(xmlNs, next) == 0, "ns.next");
_Static_assert(offsetof(xmlNs, type) == 8, "ns.type");
_Static_assert(offsetof(xmlNs, href) == 16, "ns.href");
_Static_assert(offsetof(xmlNs, prefix) == 24, "ns.prefix");
_Static_assert(sizeof(xmlNode) == 120, "xmlNode size");
_Static_assert(offsetof(xmlNode, type) == 8, "node.type");
_Static_assert(offsetof(xmlNode, name) == 16, "node.name");
_Static_assert(offsetof(xmlNode, children) == 24, "node.children");
_Static_assert(offsetof(xmlNode, last) == 32, "node.last");
_Static_assert(offsetof(xmlNode, parent) == 40, "node.parent");
_Static_assert(offsetof(xmlNode, next) == 48, "node.next");
_Static_assert(offsetof(xmlNode, prev) == 56, "node.prev");
_Static_assert(offsetof(xmlNode, doc) == 64, "node.doc");
_Static_assert(offsetof(xmlNode, ns) == 72, "node.ns");
_Static_assert(offsetof(xmlNode, properties) == 88, "node.properties");
_Static_assert(offsetof(xmlNode, line) == 112, "node.line");
_Static_assert(sizeof(xmlAttr) == 96, "guest xmlAttr prefix size");
_Static_assert(offsetof(xmlAttr, name) == 16, "attr.name");
_Static_assert(offsetof(xmlAttr, ns) == 72, "attr.ns");
_Static_assert(sizeof(xmlDoc) == 176, "xmlDoc size");
_Static_assert(offsetof(xmlDoc, children) == 24, "doc.children");
_Static_assert(offsetof(xmlDoc, version) == 104, "doc.version");
_Static_assert(offsetof(xmlDoc, encoding) == 112, "doc.encoding");
_Static_assert(offsetof(xmlError, code) == 4, "err.code");
_Static_assert(offsetof(xmlError, message) == 8, "err.message");
_Static_assert(offsetof(xmlError, level) == 16, "err.level");
_Static_assert(offsetof(xmlError, line) == 32, "err.line");
_Static_assert(sizeof(xmlError) == 88, "xmlError size");

// SAX1 callbacks used in tests; all slots are 8-byte function pointers on LP64.
typedef void (*cl_sax_startElement)(void *userData, const xmlChar *name, const xmlChar **atts);
typedef void (*cl_sax_endElement)(void *userData, const xmlChar *name);
typedef void (*cl_sax_characters)(void *userData, const xmlChar *ch, int len);

typedef struct _xmlSAXHandler {
    void (*internalSubset)(void);
    void (*isStandalone)(void);
    void (*hasInternalSubset)(void);
    void (*hasExternalSubset)(void);
    void (*resolveEntity)(void);
    void (*getEntity)(void);
    void (*entityDecl)(void);
    void (*notationDecl)(void);
    void (*attributeDecl)(void);
    void (*elementDecl)(void);
    void (*unparsedEntityDecl)(void);
    void (*setDocumentLocator)(void);
    void (*startDocument)(void);
    void (*endDocument)(void);
    cl_sax_startElement startElement;
    cl_sax_endElement endElement;
    void (*reference)(void);
    cl_sax_characters characters;
    void (*ignorableWhitespace)(void);
    void (*processingInstruction)(void);
    void (*comment)(void);
    void (*warning)(void);
    void (*error)(void);
    void (*fatalError)(void);
    void (*getParameterEntity)(void);
    void (*cdataBlock)(void);
    void (*externalSubset)(void);
    unsigned int initialized;
    void *_private;
    void (*startElementNs)(void);
    void (*endElementNs)(void);
    void (*serror)(void);
} xmlSAXHandler;

_Static_assert(sizeof(xmlSAXHandler) == 256, "xmlSAXHandler size");
_Static_assert(offsetof(xmlSAXHandler, startElement) == 112, "sax.startElement");
_Static_assert(offsetof(xmlSAXHandler, characters) == 136, "sax.characters");
_Static_assert(offsetof(xmlSAXHandler, initialized) == 216, "sax.initialized");

typedef struct _xmlNodeSet {
    int nodeNr;
    int nodeMax;
    xmlNode **nodeTab;
} xmlNodeSet;

typedef struct _xmlXPathObject {
    int type;
    xmlNodeSet *nodesetval;
    int boolval;
    double floatval;
    xmlChar *stringval;
    void *user;
    int index;
    void *user2;
    int index2;
} xmlXPathObject;

_Static_assert(sizeof(xmlXPathObject) == 72, "xmlXPathObject size");
_Static_assert(offsetof(xmlXPathObject, nodesetval) == 8, "xpath.nodesetval");
_Static_assert(offsetof(xmlXPathObject, stringval) == 32, "xpath.stringval");
_Static_assert(sizeof(xmlNodeSet) == 16, "xmlNodeSet size");
_Static_assert(offsetof(xmlNodeSet, nodeTab) == 8, "nodeset.nodeTab");

#define XML_ELEMENT_NODE 1
#define XML_ATTRIBUTE_NODE 2
#define XML_TEXT_NODE 3
#define XML_CDATA_SECTION_NODE 4
#define XML_ENTITY_REF_NODE 5
#define XML_DOCUMENT_NODE 9
#define XML_NAMESPACE_DECL 18

#define XML_PARSE_RECOVER 1
#define XML_PARSE_NOENT 2
#define XML_PARSE_DTDLOAD 4
#define XML_PARSE_DTDATTR 8
#define XML_PARSE_DTDVALID 16
#define XML_PARSE_NOERROR 32
#define XML_PARSE_NOWARNING 64
#define XML_PARSE_NONET 2048
#define XML_PARSE_NOCDATA 16384

#define XML_CHAR_ENCODING_NONE 0
#define XML_CHAR_ENCODING_UTF8 1

#define XML_SUBSTITUTE_NONE 0
#define XML_SUBSTITUTE_REF 1

#define XML_READER_TYPE_ELEMENT 1
#define XML_READER_TYPE_ATTRIBUTE 2
#define XML_READER_TYPE_TEXT 3
#define XML_READER_TYPE_END_ELEMENT 15

#define XPATH_NODESET 1

void xmlInitParser(void);
void xmlCheckVersion(int version);

// Every xmlChar* returned by these functions is owned by the caller and must be
// released with xmlFree (never free(), never freed directly via another family):
void *xmlNodeGetContent(const xmlNode *cur);
void *xmlGetProp(const xmlNode *node, const xmlChar *name);
void *xmlGetNsProp(const xmlNode *node, const xmlChar *name, const xmlChar *nameSpace);
void *xmlNodeListGetString(xmlDoc *doc, const xmlNode *list, int inLine);
void *xmlBuildQName(const xmlChar *ncname, const xmlChar *prefix, xmlChar *memory, int len);
void *xmlEncodeSpecialChars(const xmlDoc *doc, const xmlChar *input);
void *xmlStrdup(const xmlChar *cur);
void *xmlStrndup(const xmlChar *cur, int len);
void *xmlStringDecodeEntities(void *ctxt, const xmlChar *str, int what, xmlChar end, xmlChar end2, xmlChar end3);
void *xmlTextReaderGetAttribute(void *reader, const xmlChar *name);

// xmlFreeDoc/xmlFreeNode/xmlFree release trees/strings allocated by libxml2.
void xmlFree(void *p);
void xmlFreeDoc(void *doc);
void xmlFreeNode(void *node);

// Borrowed pointers: must NOT be freed by the caller.
const xmlError *xmlGetLastError(void);
const xmlChar *xmlBufContent(const void *buf);
const xmlChar *xmlBufferContent(const void *buf);
const xmlChar *xmlTextReaderConstName(void *reader);
const xmlChar *xmlTextReaderConstValue(void *reader);

void *xmlReadMemory(const char *buffer, int size, const char *filename, const char *encoding, int options);
void *xmlReadFile(const char *url, const char *encoding, int options);
void *xmlReadDoc(const xmlChar *cur, const char *url, const char *encoding, int options);
void *xmlParseMemory(const char *buffer, int size);
xmlNode *xmlDocGetRootElement(const xmlDoc *doc);
xmlAttr *xmlSetProp(xmlNode *node, const xmlChar *name, const xmlChar *value);
xmlAttr *xmlNewProp(xmlNode *node, const xmlChar *name, const xmlChar *value);
xmlNs *xmlNewNs(xmlNode *node, const xmlChar *href, const xmlChar *prefix);
void xmlSetNs(xmlNode *node, xmlNs *ns);
xmlNode *xmlFirstElementChild(xmlNode *parent);
xmlNode *xmlNextElementSibling(xmlNode *node);
unsigned long xmlChildElementCount(const xmlNode *parent);
int xmlNodeIsText(const xmlNode *node);
int xmlStrcmp(const xmlChar *str1, const xmlChar *str2);
int xmlStrlen(const xmlChar *str);
int xmlStrEqual(const xmlChar *str1, const xmlChar *str2);
const xmlChar *xmlStrchr(const xmlChar *str, xmlChar val);
void *xmlCopyNode(xmlNode *node, int recursive);
void *xmlGetNsList(const xmlDoc *doc, const xmlNode *node);

void *xmlBufferCreate(void);
void xmlBufferFree(void *buf);
int xmlBufferLength(const void *buf);
int xmlNodeDump(void *buf, void *doc, void *cur, int level, int format);
void xmlDocDumpMemory(void *doc, void *mem, void *size);
void xmlDocDumpMemoryEnc(void *doc, void *mem, void *size, const char *encoding);
void *xmlNewDoc(const xmlChar *version);
xmlNode *xmlNewNode(xmlNs *ns, const xmlChar *name);
xmlNode *xmlNewChild(xmlNode *parent, xmlNs *ns, const xmlChar *name, const xmlChar *content);

void *xmlParserInputBufferCreateMem(const char *mem, int size, int enc);
void xmlFreeParserInputBuffer(void *in);
void *xmlNewTextReader(void *input, const char *uri);
void *xmlNewTextReaderFilename(const char *uri);
void xmlFreeTextReader(void *reader);
int xmlTextReaderSetup(void *reader, void *input, const char *url, const char *encoding, int options);
int xmlTextReaderRead(void *reader);
int xmlTextReaderNodeType(void *reader);
int xmlTextReaderHasAttributes(void *reader);
int xmlTextReaderIsEmptyElement(void *reader);
int xmlTextReaderMoveToFirstAttribute(void *reader);
int xmlTextReaderMoveToNextAttribute(void *reader);
int xmlTextReaderNext(void *reader);
void *xmlTextReaderCurrentNode(void *reader);

void *xmlXPathNewContext(void *doc);
void xmlXPathFreeContext(void *ctxt);
void *xmlXPathEvalExpression(const xmlChar *str, void *ctxt);
void xmlXPathFreeObject(void *obj);
int xmlXPathRegisterNs(void *ctxt, const xmlChar *prefix, const xmlChar *ns_uri);

void *xmlRegexpCompile(const xmlChar *regexp);
int xmlRegexpExec(void *re, const xmlChar *value);
void xmlRegFreeRegexp(void *re);

void xmlSAX2InitDefaultSAXHandler(xmlSAXHandler *hdlr, int warning);
int xmlSAXUserParseMemory(xmlSAXHandler *sax, void *user_data, const char *buffer, int size);
void xmlSetStructuredErrorFunc(void *ctx, void (*handler)(void *, const void *));
int xmlSubstituteEntitiesDefault(int val);
void xmlStopParser(void *ctxt);
int xmlCtxtUseOptions(void *ctxt, int options);
void *xmlNewParserCtxt(void);
void xmlFreeParserCtxt(void *ctxt);
int xmlParseChunk(void *ctxt, const char *chunk, int size, int terminate);
void *xmlCreatePushParserCtxt(void *sax, void *user_data, const char *chunk, int size, const char *filename);

void *xmlAllocOutputBuffer(void *encoder);
int xmlOutputBufferClose(void *out);
void xmlNodeDumpOutput(void *buf, void *doc, void *cur, int level, int format, const char *encoding);

unsigned long xmlBufUse(void *buf);

#endif
