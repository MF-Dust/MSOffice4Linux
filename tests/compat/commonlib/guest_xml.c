// Mach-O guest tests for /usr/lib/libxml2.2.dylib bindings.
#include "min_libc.h"
#include "min_xml2.h"

#define XPATH_NUMBER 3

static char *append_str(char *dst, unsigned long cap, unsigned long *pos, const char *s) {
    unsigned long n = cl_strlen(s);
    if (*pos + n + 1 > cap) return NULL;
    for (unsigned long i = 0; i < n; ++i) dst[(*pos)++] = s[i];
    dst[*pos] = '\0';
    return dst;
}

static int test_ns_text(const char *tmp) {
    (void)tmp;
    xmlInitParser();
    const char *xml =
        "<office:document xmlns:office=\"urn:office\" xmlns=\"urn:def\" custom=\"属性值\">"
        "<office:body><p xml:space=\"preserve\">方案 C &amp; 文本</p><p>第二段</p></office:body>"
        "</office:document>";
    xmlDoc *doc = xmlReadMemory(xml, (int)cl_strlen(xml), NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (!doc || doc->type != XML_DOCUMENT_NODE) return 11;

    xmlNode *root = xmlDocGetRootElement(doc);
    if (!root || root->type != XML_ELEMENT_NODE) return 12;
    if (!xmlStrEqual(root->name, (const xmlChar *)"document")) return 13;
    if (!root->ns || !root->ns->href || !xmlStrEqual(root->ns->href, (const xmlChar *)"urn:office")) return 14;
    if (!root->ns->prefix || !xmlStrEqual(root->ns->prefix, (const xmlChar *)"office")) return 15;

    // xmlGetNsList returns a NULL-terminated array of borrowed xmlNs*; free only the array.
    xmlNs **nslist = (xmlNs **)xmlGetNsList(doc, root);
    if (!nslist) return 16;
    int ns_count = 0;
    while (nslist[ns_count]) ++ns_count;
    xmlFree(nslist);
    if (ns_count < 2) return 17;

    xmlNode *body = xmlFirstElementChild(root);
    if (!body || !xmlStrEqual(body->name, (const xmlChar *)"body")) return 18;
    if (!body->ns || !xmlStrEqual(body->ns->href, (const xmlChar *)"urn:office")) return 19;
    if (xmlChildElementCount(body) != 2) return 20;

    xmlNode *p1 = xmlFirstElementChild(body);
    if (!p1 || !xmlStrEqual(p1->name, (const xmlChar *)"p")) return 21;
    if (!p1->ns || p1->ns->prefix != NULL || !xmlStrEqual(p1->ns->href, (const xmlChar *)"urn:def")) return 22;
    xmlNode *p2 = xmlNextElementSibling(p1);
    if (!p2 || p2 == p1 || !xmlStrEqual(p2->name, (const xmlChar *)"p")) return 23;
    if (xmlNextElementSibling(p2) != NULL || xmlFirstElementChild(p1) != NULL) return 24;

    xmlChar *t1 = (xmlChar *)xmlNodeGetContent(p1);
    if (!t1 || !xmlStrEqual(t1, (const xmlChar *)"方案 C & 文本")) return 25;
    xmlFree(t1); // xmlNodeGetContent -> xmlFree, never free()
    xmlChar *t2 = (xmlChar *)xmlNodeGetContent(p2);
    if (!t2 || !xmlStrEqual(t2, (const xmlChar *)"第二段")) return 26;
    xmlFree(t2);

    if (!xmlNodeIsText(p1->children) || xmlNodeIsText(p1)) return 27;
    xmlChar *liststr = (xmlChar *)xmlNodeListGetString(doc, p1->children, 1);
    if (!liststr || !xmlStrEqual(liststr, (const xmlChar *)"方案 C & 文本")) return 28;
    xmlFree(liststr);

    // Properties: xml:space via namespace-aware lookup, custom via xmlGetProp, modification via xmlSetProp.
    if (!p1->properties || !p1->properties->name) return 29;
    xmlChar *sp = (xmlChar *)xmlGetNsProp(p1, (const xmlChar *)"space", (const xmlChar *)"http://www.w3.org/XML/1998/namespace");
    if (!sp || !xmlStrEqual(sp, (const xmlChar *)"preserve")) return 30;
    xmlFree(sp);
    xmlChar *cust = (xmlChar *)xmlGetProp(root, (const xmlChar *)"custom");
    if (!cust || !xmlStrEqual(cust, (const xmlChar *)"属性值")) return 31;
    xmlFree(cust);
    xmlAttr *setr = xmlSetProp(p1, (const xmlChar *)"custom", (const xmlChar *)"新值");
    if (!setr || setr->type != XML_ATTRIBUTE_NODE) return 32;
    xmlChar *cust2 = (xmlChar *)xmlGetProp(p1, (const xmlChar *)"custom");
    if (!cust2 || !xmlStrEqual(cust2, (const xmlChar *)"新值")) return 33;
    xmlFree(cust2);

    // String helpers (xmlStrdup/xmlStrndup/xmlBuildQName/xmlEncodeSpecialChars -> xmlFree).
    if (xmlStrcmp((const xmlChar *)"abc", (const xmlChar *)"abc") != 0) return 34;
    if (xmlStrcmp((const xmlChar *)"a", (const xmlChar *)"b") >= 0) return 35;
    if (!xmlStrEqual((const xmlChar *)"同", (const xmlChar *)"同") || xmlStrEqual((const xmlChar *)"a", (const xmlChar *)"b")) return 36;
    if (xmlStrlen((const xmlChar *)"中文") != 6) return 37;
    const xmlChar *ch = xmlStrchr((const xmlChar *)"abc", 'b');
    if (!ch || ch[0] != 'b') return 38;
    void *sdup = xmlStrdup((const xmlChar *)"副本"); xmlFree(sdup);
    xmlChar *snd = (xmlChar *)xmlStrndup((const xmlChar *)"abcdef", 3);
    if (!snd || !xmlStrEqual(snd, (const xmlChar *)"abc")) return 39;
    xmlFree(snd);
    xmlChar *qn = (xmlChar *)xmlBuildQName((const xmlChar *)"nc", (const xmlChar *)"pre", NULL, 0);
    if (!qn || !xmlStrEqual(qn, (const xmlChar *)"pre:nc")) return 40;
    xmlFree(qn);
    xmlChar *enc = (xmlChar *)xmlEncodeSpecialChars(doc, (const xmlChar *)"<a&b>");
    if (!enc || !xmlStrEqual(enc, (const xmlChar *)"&lt;a&amp;b&gt;")) return 41;
    xmlFree(enc);

    // Serialization via xmlBuffer + xmlNodeDump and re-parse.
    void *buf = xmlBufferCreate();
    if (!buf) return 42;
    int dumped = xmlNodeDump(buf, doc, root, 0, 1);
    int blen = xmlBufferLength(buf);
    const xmlChar *bcontent = xmlBufferContent(buf);
    if (dumped <= 0 || blen <= 0 || !bcontent || (unsigned long)blen != (unsigned long)dumped) return 43;
    xmlDoc *redoc = xmlReadMemory((const char *)bcontent, blen, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (!redoc) return 44;
    xmlNode *rebody = xmlFirstElementChild(xmlDocGetRootElement(redoc));
    xmlNode *rep1 = xmlFirstElementChild(rebody);
    xmlChar *retxt = (xmlChar *)xmlNodeGetContent(rep1);
    if (!retxt || !xmlStrEqual(retxt, (const xmlChar *)"方案 C & 文本")) return 45;
    xmlFree(retxt);
    xmlFreeDoc(redoc);
    xmlBufferFree(buf);

    // xmlDocDumpMemory / xmlDocDumpMemoryEnc -> mem released with xmlFree.
    xmlChar *mem = NULL; int msize = 0;
    xmlDocDumpMemory(doc, &mem, &msize);
    if (!mem || msize <= 0) return 46;
    xmlDoc *redoc2 = xmlReadMemory((const char *)mem, msize, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (!redoc2) return 47;
    xmlFreeDoc(redoc2);
    xmlFree(mem);

    xmlChar *mem2 = NULL; int msize2 = 0;
    xmlDocDumpMemoryEnc(doc, &mem2, &msize2, "UTF-8");
    if (!mem2 || msize2 <= 0) return 48;
    xmlFree(mem2);

    // xmlOutputBuffer API (D5 uses these in serialization paths).
    void *ob = xmlAllocOutputBuffer(NULL);
    if (!ob) return 49;
    xmlNodeDumpOutput(ob, doc, root, 0, 1, "UTF-8");
    if (xmlOutputBufferClose(ob) != 0) return 50;

    // Build a new document tree and free it.
    xmlDoc *ndoc = (xmlDoc *)xmlNewDoc((const xmlChar *)"1.0");
    if (!ndoc) return 51;
    xmlNode *nroot = xmlNewNode(NULL, (const xmlChar *)"root");
    if (!nroot) return 52;
    // Attach root to doc by assigning doc->children/doc->last? Use xmlNewChild on doc is not declared;
    // xmlNewChild requires xmlNode* parent, so build standalone tree and free via xmlFreeNode or attach to doc:
    nroot->doc = ndoc;
    ndoc->children = nroot; ndoc->last = nroot;
    xmlNs *bns = xmlNewNs(nroot, (const xmlChar *)"urn:built", (const xmlChar *)"b");
    if (!bns) return 53;
    xmlSetNs(nroot, bns);
    if (!nroot->ns || !xmlStrEqual(nroot->ns->prefix, (const xmlChar *)"b")) return 54;
    xmlNode *nchild = xmlNewChild(nroot, NULL, (const xmlChar *)"item", (const xmlChar *)"你好");
    if (!nchild || xmlChildElementCount(nroot) != 1) return 55;
    if (!xmlNewProp(nchild, (const xmlChar *)"k", (const xmlChar *)"v")) return 56;
    xmlChar *nc = (xmlChar *)xmlNodeGetContent(nchild);
    if (!nc || !xmlStrEqual(nc, (const xmlChar *)"你好")) return 57;
    xmlFree(nc);
    xmlNode *copy = (xmlNode *)xmlCopyNode(nroot, 1);
    if (!copy || xmlChildElementCount(copy) != 1) return 58;
    xmlFreeNode(copy);
    xmlFreeDoc(ndoc);

    xmlFreeDoc(doc);
    printf("XML_NS_TEXT_DETAIL ns_count=%d dumped=%d\n", ns_count, dumped);
    return 0;
}

static int test_bad_syntax(const char *tmp) {
    (void)tmp;
    xmlInitParser();
    int opts = XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;
    const char *bad = "<r>\n  <a>\n  </r>";
    xmlDoc *d = xmlReadMemory(bad, (int)cl_strlen(bad), NULL, NULL, opts);
    if (d != NULL) return 11;
    const xmlError *err = xmlGetLastError();
    if (!err || err->code == 0 || err->line != 3) {
        printf("bad syntax err=%p code=%d line=%d\n", (void *)err, err ? err->code : 0, err ? err->line : 0);
        return 12;
    }
    if (err->message == NULL) return 13;

    // Truncated unclosed XML also fails cleanly.
    const char *trunc = "<root>\n  <unclosed>";
    xmlDoc *d2 = xmlReadMemory(trunc, (int)cl_strlen(trunc), NULL, NULL, opts);
    if (d2 != NULL) return 14;

    // Legacy xmlParseMemory wrapper forces NONET and behaves cleanly.
    if (xmlParseMemory("<broken>", 8) != NULL) return 15;
    void *okdoc = xmlParseMemory("<ok/>", 5);
    if (!okdoc) return 16;
    xmlFreeDoc(okdoc);

    // xmlReadDoc with NONET.
    void *ddoc = xmlReadDoc((const xmlChar *)"<d><c/></d>", NULL, NULL, opts);
    if (!ddoc || !xmlStrEqual(xmlDocGetRootElement((xmlDoc *)ddoc)->name, (const xmlChar *)"d")) return 17;
    xmlFreeDoc(ddoc);

    // xmlCheckVersion with SDK version (20904) and xmlSubstituteEntitiesDefault save/restore.
    xmlCheckVersion(20904);
    int oldsub = xmlSubstituteEntitiesDefault(0);
    (void)xmlSubstituteEntitiesDefault(oldsub);

    printf("XML_BAD_SYNTAX_DETAIL line=%d code=%d\n", err->line, err->code);
    return 0;
}

static int doc_has_canary(xmlDoc *doc, const char *canary) {
    if (!doc) return 0;
    xmlNode *root = xmlDocGetRootElement(doc);
    if (!root) return 0;
    int found = 0;
    xmlChar *content = (xmlChar *)xmlNodeGetContent(root);
    if (content) {
        if (cl_contains((const char *)content, canary)) found = 1;
        xmlFree(content);
    }
    xmlChar *mem = NULL; int msize = 0;
    xmlDocDumpMemory(doc, &mem, &msize);
    if (mem) {
        if (cl_contains((const char *)mem, canary)) found = 1;
        xmlFree(mem);
    }
    void *buf = xmlBufferCreate();
    if (buf) {
        xmlNodeDump(buf, doc, root, 0, 0);
        const xmlChar *bc = xmlBufferContent(buf);
        if (bc && cl_contains((const char *)bc, canary)) found = 1;
        xmlBufferFree(buf);
    }
    return found;
}

static int test_xxe_deny(const char *http_base, const char *canary, const char *file_url) {
    if (!http_base || !canary || !file_url || cl_strlen(canary) < 16) return 10;
    xmlInitParser();
    int base_opts = XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;

    // 1) HTTP external entity WITH NOENT explicitly requested.
    char xml1[1024]; unsigned long pos = 0;
    if (!append_str(xml1, sizeof(xml1), &pos, "<!DOCTYPE r [ <!ENTITY xxe SYSTEM \"")) return 11;
    if (!append_str(xml1, sizeof(xml1), &pos, http_base)) return 12;
    if (!append_str(xml1, sizeof(xml1), &pos, "/xxe\"> ]><r>&xxe;</r>")) return 13;
    int parsed_ok = 0, clean_err = 0;
    xmlDoc *d1 = xmlReadMemory(xml1, (int)cl_strlen(xml1), NULL, NULL, base_opts | XML_PARSE_NOENT);
    if (d1) {
        ++parsed_ok;
        if (doc_has_canary(d1, canary)) return 14;
        xmlFreeDoc(d1);
    } else {
        ++clean_err;
    }

    // 2) Local file canary external entity, multiple entry points and option modes.
    char xml2[2048]; pos = 0;
    if (!append_str(xml2, sizeof(xml2), &pos, "<!DOCTYPE r [ <!ENTITY xxe SYSTEM \"")) return 15;
    if (!append_str(xml2, sizeof(xml2), &pos, file_url)) return 16;
    if (!append_str(xml2, sizeof(xml2), &pos, "\"> ]><r>&xxe;</r>")) return 17;

    int modes[2] = { base_opts | XML_PARSE_NOENT, base_opts };
    for (int m = 0; m < 2; ++m) {
        xmlDoc *d = xmlReadMemory(xml2, (int)cl_strlen(xml2), NULL, NULL, modes[m]);
        if (d) {
            ++parsed_ok;
            if (doc_has_canary(d, canary)) return 18;
            xmlFreeDoc(d);
        } else {
            ++clean_err;
        }
        // Also exercise legacy wrappers under the same global deny loader.
        xmlDoc *d2 = (xmlDoc *)xmlParseMemory(xml2, (int)cl_strlen(xml2));
        if (d2) {
            ++parsed_ok;
            if (doc_has_canary(d2, canary)) return 19;
            xmlFreeDoc(d2);
        } else {
            ++clean_err;
        }
        xmlDoc *d3 = (xmlDoc *)xmlReadDoc((const xmlChar *)xml2, NULL, NULL, modes[m]);
        if (d3) {
            ++parsed_ok;
            if (doc_has_canary(d3, canary)) return 20;
            xmlFreeDoc(d3);
        } else {
            ++clean_err;
        }
    }

    // 3) Even if guest flips global entity substitution to 1, external entities stay blocked.
    int oldsub = xmlSubstituteEntitiesDefault(1);
    xmlDoc *ds = (xmlDoc *)xmlParseMemory(xml2, (int)cl_strlen(xml2));
    if (ds) {
        ++parsed_ok;
        if (doc_has_canary(ds, canary)) return 21;
        xmlFreeDoc(ds);
    } else {
        ++clean_err;
    }
    (void)xmlSubstituteEntitiesDefault(oldsub);

    // 4) xmlReadFile on remote http:// URL and xmlNewTextReaderFilename on remote URL -> NULL, 0 connections.
    char httpdoc[256]; pos = 0;
    if (!append_str(httpdoc, sizeof(httpdoc), &pos, http_base)) return 22;
    if (!append_str(httpdoc, sizeof(httpdoc), &pos, "/main.xml")) return 23;
    if (xmlReadFile(httpdoc, NULL, base_opts) != NULL) return 24;
    if (xmlNewTextReaderFilename(httpdoc) != NULL) return 25;

    printf("XML_XXE_DENY_DETAIL parsed_ok=%d clean_err=%d canary_absent=1\n", parsed_ok, clean_err);
    return 0;
}

static int test_local_file(const char *tmp) {
    char path[1024];
    if (!cl_join_path(path, sizeof(path), tmp, "本地 文档.xml")) return 10;
    xmlInitParser();
    int opts = XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;
    xmlDoc *doc = xmlReadFile(path, NULL, opts);
    if (!doc) {
        const xmlError *e = xmlGetLastError();
        printf("xmlReadFile failed path=[%s] err=%s code=%d\n", path,
               e && e->message ? e->message : "(null)", e ? e->code : 0);
        return 11;
    }
    xmlNode *root = xmlDocGetRootElement(doc);
    if (!root || !xmlStrEqual(root->name, (const xmlChar *)"local")) return 12;
    xmlNode *msg = xmlFirstElementChild(root);
    if (!msg || !xmlStrEqual(msg->name, (const xmlChar *)"msg")) return 13;
    xmlChar *txt = (xmlChar *)xmlNodeGetContent(msg);
    if (!txt || !xmlStrEqual(txt, (const xmlChar *)"本地文件正文")) return 14;
    xmlFree(txt);
    xmlFreeDoc(doc);

    void *tr = xmlNewTextReaderFilename(path);
    if (!tr) return 15;
    int found_msg = 0;
    while (xmlTextReaderRead(tr) == 1) {
        if (xmlTextReaderNodeType(tr) == XML_READER_TYPE_ELEMENT &&
            xmlStrEqual(xmlTextReaderConstName(tr), (const xmlChar *)"msg")) found_msg = 1;
    }
    xmlFreeTextReader(tr);
    if (!found_msg) return 16;
    printf("XML_LOCAL_FILE_DETAIL local_ok=1\n");
    return 0;
}

typedef struct ReaderScan {
    int roots;
    int items;
    int empty_items;
    int has_attr_root;
    int get_attr_ok;
    int cur_node_ok;
} ReaderScan;

static int test_reader_xpath_regexp(const char *tmp) {
    (void)tmp;
    xmlInitParser();
    const char *xml = "<root xmlns=\"urn:d\" a=\"v1\"><item a=\"x\">txt1</item><item/></root>";
    void *in = xmlParserInputBufferCreateMem(xml, (int)cl_strlen(xml), XML_CHAR_ENCODING_UTF8);
    if (!in) return 11;
    void *tr = xmlNewTextReader(in, "mem-uri");
    if (!tr) return 12;

    ReaderScan rs = {0, 0, 0, 0, 0, 0};
    int rc;
    while ((rc = xmlTextReaderRead(tr)) == 1) {
        int type = xmlTextReaderNodeType(tr);
        const xmlChar *nm = xmlTextReaderConstName(tr);
        if (type == XML_READER_TYPE_ELEMENT) {
            if (xmlStrEqual(nm, (const xmlChar *)"root")) {
                rs.roots++;
                if (xmlTextReaderHasAttributes(tr) == 1) rs.has_attr_root = 1;
                if (xmlTextReaderIsEmptyElement(tr) == 0) {
                    // Attribute access without moving away permanently from element semantics:
                    void *av = xmlTextReaderGetAttribute(tr, (const xmlChar *)"a");
                    if (av) {
                        if (xmlStrEqual((const xmlChar *)av, (const xmlChar *)"v1")) rs.get_attr_ok = 1;
                        xmlFree(av);
                    }
                    if (xmlTextReaderCurrentNode(tr)) rs.cur_node_ok = 1;
                }
            } else if (xmlStrEqual(nm, (const xmlChar *)"item")) {
                rs.items++;
                if (xmlTextReaderIsEmptyElement(tr)) rs.empty_items++;
            }
        }
    }
    xmlFreeTextReader(tr); // owns `in` from xmlNewTextReader
    if (rc != 0 || rs.roots != 1 || rs.items != 2 || rs.empty_items != 1 ||
        rs.has_attr_root != 1 || rs.get_attr_ok != 1 || rs.cur_node_ok != 1) {
        printf("reader scan rc=%d roots=%d items=%d empty=%d ha=%d ga=%d cn=%d\n",
               rc, rs.roots, rs.items, rs.empty_items, rs.has_attr_root, rs.get_attr_ok, rs.cur_node_ok);
        return 13;
    }

    // xmlTextReaderSetup + xmlTextReaderMoveToFirstAttribute/MoveToNextAttribute + xmlTextReaderNext.
    void *in_b = xmlParserInputBufferCreateMem(xml, (int)cl_strlen(xml), XML_CHAR_ENCODING_UTF8);
    void *tr_b = xmlNewTextReader(in_b, "b-uri");
    void *in_c = xmlParserInputBufferCreateMem(xml, (int)cl_strlen(xml), XML_CHAR_ENCODING_UTF8);
    int setup_rc = xmlTextReaderSetup(tr_b, in_c, "c-uri", NULL, XML_PARSE_NONET);
    if (setup_rc != 0) { xmlFreeTextReader(tr_b); return 14; }
    int saw_attr_move = 0, moved_attr_ok = 0, attr_iter = 0;
    while ((rc = xmlTextReaderRead(tr_b)) == 1) {
        if (xmlTextReaderNodeType(tr_b) == XML_READER_TYPE_ELEMENT &&
            xmlStrEqual(xmlTextReaderConstName(tr_b), (const xmlChar *)"root")) {
            saw_attr_move = 1;
            if (xmlTextReaderMoveToFirstAttribute(tr_b) == 1) {
                for (;;) {
                    if (xmlStrEqual(xmlTextReaderConstName(tr_b), (const xmlChar *)"a") &&
                        xmlStrEqual(xmlTextReaderConstValue(tr_b), (const xmlChar *)"v1")) moved_attr_ok = 1;
                    int mnext = xmlTextReaderMoveToNextAttribute(tr_b);
                    ++attr_iter;
                    if (mnext != 1 || attr_iter > 10) break;
                }
            }
            break;
        }
    }
    xmlFreeTextReader(tr_b);

    int saw_next_move = 0;
    void *in_d = xmlParserInputBufferCreateMem(xml, (int)cl_strlen(xml), XML_CHAR_ENCODING_UTF8);
    void *tr_c = xmlNewTextReader(in_d, "d-uri");
    if (!in_d || !tr_c) { if (tr_c) xmlFreeTextReader(tr_c); return 15; }
    if (xmlTextReaderRead(tr_c) == 1 && xmlTextReaderNodeType(tr_c) == XML_READER_TYPE_ELEMENT) {
        // xmlTextReaderNext skips current element subtree; must land after </root> or at EOF (1 or 0).
        int nrc = xmlTextReaderNext(tr_c);
        if (nrc == 0 || nrc == 1) saw_next_move = 1;
    }
    xmlFreeTextReader(tr_c);
    if (!saw_attr_move || !saw_next_move || !moved_attr_ok) return 15;

    // Standalone xmlFreeParserInputBuffer on an unused input buffer.
    void *in_unused = xmlParserInputBufferCreateMem("<u/>", 4, XML_CHAR_ENCODING_UTF8);
    if (!in_unused) return 16;
    xmlFreeParserInputBuffer(in_unused);

    // XPath with namespace registration.
    xmlDoc *doc = xmlReadMemory(xml, (int)cl_strlen(xml), NULL, NULL, XML_PARSE_NONET);
    if (!doc) return 17;
    void *xp = xmlXPathNewContext(doc);
    if (!xp) return 18;
    if (xmlXPathRegisterNs(xp, (const xmlChar *)"d", (const xmlChar *)"urn:d") != 0) return 19;
    xmlXPathObject *xo = (xmlXPathObject *)xmlXPathEvalExpression((const xmlChar *)"/d:root/d:item", xp);
    if (!xo || xo->type != XPATH_NODESET || !xo->nodesetval || xo->nodesetval->nodeNr != 2) return 20;
    if (!xo->nodesetval->nodeTab || !xo->nodesetval->nodeTab[0] ||
        !xmlStrEqual(xo->nodesetval->nodeTab[0]->name, (const xmlChar *)"item")) return 21;
    xmlXPathFreeObject(xo);

    xmlXPathObject *xn = (xmlXPathObject *)xmlXPathEvalExpression((const xmlChar *)"count(/d:root/d:item)", xp);
    if (!xn || xn->type != XPATH_NUMBER || xn->floatval != 2.0) return 22;
    xmlXPathFreeObject(xn);
    xmlXPathFreeContext(xp);
    xmlFreeDoc(doc);

    // Regular expressions.
    void *re = xmlRegexpCompile((const xmlChar *)"item[0-9]+");
    if (!re) return 23;
    if (xmlRegexpExec(re, (const xmlChar *)"item12") != 1 || xmlRegexpExec(re, (const xmlChar *)"itemx") != 0) return 24;
    xmlRegFreeRegexp(re);

    printf("XML_READER_XPATH_REGEXP_DETAIL reader_items=%d xpath_nodes=2\n", rs.items);
    return 0;
}

typedef struct SaxCtx { int starts; int ends; int chars; int saw_top; int saw_child; } SaxCtx;

static void sax_on_start(void *ud, const xmlChar *name, const xmlChar **atts) {
    SaxCtx *c = (SaxCtx *)ud;
    c->starts++;
    if (xmlStrEqual(name, (const xmlChar *)"top")) c->saw_top = 1;
    if (xmlStrEqual(name, (const xmlChar *)"child")) c->saw_child = 1;
    if (atts && atts[0]) {
        // Attributes come as name/value pairs ending with NULL.
        (void)atts[0];
    }
}
static void sax_on_end(void *ud, const xmlChar *name) {
    (void)name;
    ((SaxCtx *)ud)->ends++;
}
static void sax_on_chars(void *ud, const xmlChar *ch, int len) {
    SaxCtx *c = (SaxCtx *)ud;
    if (ch && len > 0) c->chars += len;
}

static int test_push_sax(const char *tmp) {
    (void)tmp;
    xmlInitParser();
    // xmlSAX2InitDefaultSAXHandler initializes a valid 256-byte xmlSAXHandler.
    xmlSAXHandler hdef;
    memset(&hdef, 0, sizeof(hdef));
    xmlSAX2InitDefaultSAXHandler(&hdef, 1);
    if (hdef.initialized == 0) return 11;

    const char *sx = "<top a=\"1\">hello<child/></top>";
    xmlSAXHandler h;
    memset(&h, 0, sizeof(h));
    h.startElement = sax_on_start;
    h.endElement = sax_on_end;
    h.characters = sax_on_chars;

    SaxCtx sc = {0, 0, 0, 0, 0};
    int r = xmlSAXUserParseMemory(&h, &sc, sx, (int)cl_strlen(sx));
    if (r != 0 || sc.starts != 2 || sc.ends != 2 || !sc.saw_top || !sc.saw_child || sc.chars < 5) {
        printf("sax r=%d starts=%d ends=%d chars=%d\n", r, sc.starts, sc.ends, sc.chars);
        return 12;
    }

    // Push parser in chunks with SAX1 handler (external entities blocked by global deny loader).
    xmlSAXHandler hp;
    memset(&hp, 0, sizeof(hp));
    hp.startElement = sax_on_start;
    hp.endElement = sax_on_end;
    SaxCtx sp = {0, 0, 0, 0, 0};
    void *pctxt = xmlCreatePushParserCtxt(&hp, &sp, sx, 9, NULL);
    if (!pctxt) return 13;
    if (xmlCtxtUseOptions(pctxt, XML_PARSE_NONET) != 0) return 14;
    int rem = (int)cl_strlen(sx) - 9;
    if (xmlParseChunk(pctxt, sx + 9, rem, 1) != 0) return 15;
    if (sp.starts != 2 || sp.ends != 2 || !sp.saw_top || !sp.saw_child) return 16;
    xmlFreeParserCtxt(pctxt);

    // xmlNewParserCtxt + xmlCtxtUseOptions + xmlStringDecodeEntities + xmlStopParser.
    void *nc = xmlNewParserCtxt();
    if (!nc || xmlCtxtUseOptions(nc, XML_PARSE_NONET) != 0) return 17;
    xmlChar *dec = (xmlChar *)xmlStringDecodeEntities(nc, (const xmlChar *)"x&amp;y", XML_SUBSTITUTE_REF, 0, 0, 0);
    if (!dec || !xmlStrEqual(dec, (const xmlChar *)"x&y")) return 18;
    xmlFree(dec);
    xmlStopParser(nc);
    xmlFreeParserCtxt(nc);

    printf("XML_PUSH_SAX_DETAIL sax_starts=%d push_starts=%d\n", sc.starts, sp.starts);
    return 0;
}

typedef struct ErrCbCtx { int calls; int max_line; } ErrCbCtx;
static void structured_cb(void *ud, const void *errp) {
    ErrCbCtx *c = (ErrCbCtx *)ud;
    const xmlError *e = (const xmlError *)errp;
    if (e) {
        c->calls++;
        if (e->line > c->max_line) c->max_line = e->line;
    }
}

static int test_error_cb(const char *tmp) {
    (void)tmp;
    xmlInitParser();
    ErrCbCtx ec = {0, 0};
    xmlSetStructuredErrorFunc(&ec, structured_cb);
    const char *bad = "<r>\n  <a>\n  </r>";
    void *d = xmlReadMemory(bad, (int)cl_strlen(bad), NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    xmlSetStructuredErrorFunc(NULL, NULL); // restore default immediately
    if (d != NULL || ec.calls == 0 || ec.max_line != 3) return 11;
    printf("XML_ERROR_CB_DETAIL cb_calls=%d max_line=%d\n", ec.calls, ec.max_line);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const char *tmp = argv[1];
    const char *sub = argv[2];
    if (cl_streq(sub, "ns_text")) return test_ns_text(tmp);
    if (cl_streq(sub, "bad_syntax")) return test_bad_syntax(tmp);
    if (cl_streq(sub, "xxe_deny")) {
        if (argc < 6) return 3;
        return test_xxe_deny(argv[3], argv[4], argv[5]);
    }
    if (cl_streq(sub, "local_file")) return test_local_file(tmp);
    if (cl_streq(sub, "reader_xpath_regexp")) return test_reader_xpath_regexp(tmp);
    if (cl_streq(sub, "push_sax")) return test_push_sax(tmp);
    if (cl_streq(sub, "error_cb")) return test_error_cb(tmp);
    return 4;
}
