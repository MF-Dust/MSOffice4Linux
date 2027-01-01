/* D9.5 libxml2 ABI, namespace, error and XXE loader probe (host C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <dlfcn.h>
#include <libxml/tree.h>
#include <libxml/parser.h>
#include <libxml/xmlmemory.h>
#include <libxml/xmlerror.h>

static int failures = 0;
static int deny_loader_calls = 0;
#define CHECK(cond, name) do { \
    if (cond) { printf("PASS_%s=1\n", name); } \
    else { printf("PASS_%s=0\n", name); failures++; } \
} while (0)

/* Function wrapper whose ADDRESS is taken and stored inside a function-pointer slot
 * for binding guest data symbol _xmlFree (which is an xmlFreeFunc variable). */
static void guest_xmlFree_fn(void *p) {
    if (p) xmlFree(p);
}
static xmlFreeFunc guest_xmlFree_slot = guest_xmlFree_fn;

static xmlParserInputPtr deny_external_loader(const char *url, const char *id, xmlParserCtxtPtr ctxt) {
    (void)id; (void)ctxt;
    deny_loader_calls++;
    printf("deny_loader_last_url=%s\n", url ? url : "(null)");
    fflush(stdout);
    return NULL;
}

static void print_layouts(void) {
    printf("LIBXML_VERSION=%d\n", LIBXML_VERSION);
    printf("sizeof_xmlElementType=%zu\n", sizeof(xmlElementType));
    printf("XML_ELEMENT_NODE=%d\nXML_ATTRIBUTE_NODE=%d\nXML_TEXT_NODE=%d\nXML_DOCUMENT_NODE=%d\nXML_NAMESPACE_DECL=%d\n",
           XML_ELEMENT_NODE, XML_ATTRIBUTE_NODE, XML_TEXT_NODE, XML_DOCUMENT_NODE, XML_NAMESPACE_DECL);
    printf("XML_PARSE_NOENT=%d\nXML_PARSE_NONET=%d\n", XML_PARSE_NOENT, XML_PARSE_NONET);

    printf("sizeof_xmlNode=%zu\n", sizeof(xmlNode));
    printf("xmlNode_off__private=%zu\n", offsetof(xmlNode, _private));
    printf("xmlNode_off_type=%zu\n", offsetof(xmlNode, type));
    printf("xmlNode_off_name=%zu\n", offsetof(xmlNode, name));
    printf("xmlNode_off_children=%zu\n", offsetof(xmlNode, children));
    printf("xmlNode_off_last=%zu\n", offsetof(xmlNode, last));
    printf("xmlNode_off_parent=%zu\n", offsetof(xmlNode, parent));
    printf("xmlNode_off_next=%zu\n", offsetof(xmlNode, next));
    printf("xmlNode_off_prev=%zu\n", offsetof(xmlNode, prev));
    printf("xmlNode_off_doc=%zu\n", offsetof(xmlNode, doc));
    printf("xmlNode_off_ns=%zu\n", offsetof(xmlNode, ns));
    printf("xmlNode_off_content=%zu\n", offsetof(xmlNode, content));
    printf("xmlNode_off_properties=%zu\n", offsetof(xmlNode, properties));
    printf("xmlNode_off_nsDef=%zu\n", offsetof(xmlNode, nsDef));
    printf("xmlNode_off_psvi=%zu\n", offsetof(xmlNode, psvi));
    printf("xmlNode_off_line=%zu\n", offsetof(xmlNode, line));
    printf("xmlNode_off_extra=%zu\n", offsetof(xmlNode, extra));

    printf("sizeof_xmlDoc=%zu\n", sizeof(xmlDoc));
    printf("xmlDoc_off__private=%zu\n", offsetof(xmlDoc, _private));
    printf("xmlDoc_off_type=%zu\n", offsetof(xmlDoc, type));
    printf("xmlDoc_off_name=%zu\n", offsetof(xmlDoc, name));
    printf("xmlDoc_off_children=%zu\n", offsetof(xmlDoc, children));
    printf("xmlDoc_off_last=%zu\n", offsetof(xmlDoc, last));
    printf("xmlDoc_off_parent=%zu\n", offsetof(xmlDoc, parent));
    printf("xmlDoc_off_next=%zu\n", offsetof(xmlDoc, next));
    printf("xmlDoc_off_prev=%zu\n", offsetof(xmlDoc, prev));
    printf("xmlDoc_off_doc=%zu\n", offsetof(xmlDoc, doc));
    printf("xmlDoc_off_compression=%zu\n", offsetof(xmlDoc, compression));
    printf("xmlDoc_off_standalone=%zu\n", offsetof(xmlDoc, standalone));
    printf("xmlDoc_off_intSubset=%zu\n", offsetof(xmlDoc, intSubset));
    printf("xmlDoc_off_extSubset=%zu\n", offsetof(xmlDoc, extSubset));
    printf("xmlDoc_off_oldNs=%zu\n", offsetof(xmlDoc, oldNs));
    printf("xmlDoc_off_version=%zu\n", offsetof(xmlDoc, version));
    printf("xmlDoc_off_encoding=%zu\n", offsetof(xmlDoc, encoding));
    printf("xmlDoc_off_ids=%zu\n", offsetof(xmlDoc, ids));
    printf("xmlDoc_off_refs=%zu\n", offsetof(xmlDoc, refs));
    printf("xmlDoc_off_URL=%zu\n", offsetof(xmlDoc, URL));
    printf("xmlDoc_off_charset=%zu\n", offsetof(xmlDoc, charset));
    printf("xmlDoc_off_dict=%zu\n", offsetof(xmlDoc, dict));
    printf("xmlDoc_off_psvi=%zu\n", offsetof(xmlDoc, psvi));
    printf("xmlDoc_off_parseFlags=%zu\n", offsetof(xmlDoc, parseFlags));
    printf("xmlDoc_off_properties=%zu\n", offsetof(xmlDoc, properties));

    printf("sizeof_xmlAttr=%zu\n", sizeof(xmlAttr));
    printf("xmlAttr_off__private=%zu\n", offsetof(xmlAttr, _private));
    printf("xmlAttr_off_type=%zu\n", offsetof(xmlAttr, type));
    printf("xmlAttr_off_name=%zu\n", offsetof(xmlAttr, name));
    printf("xmlAttr_off_children=%zu\n", offsetof(xmlAttr, children));
    printf("xmlAttr_off_last=%zu\n", offsetof(xmlAttr, last));
    printf("xmlAttr_off_parent=%zu\n", offsetof(xmlAttr, parent));
    printf("xmlAttr_off_next=%zu\n", offsetof(xmlAttr, next));
    printf("xmlAttr_off_prev=%zu\n", offsetof(xmlAttr, prev));
    printf("xmlAttr_off_doc=%zu\n", offsetof(xmlAttr, doc));
    printf("xmlAttr_off_ns=%zu\n", offsetof(xmlAttr, ns));
    printf("xmlAttr_off_atype=%zu\n", offsetof(xmlAttr, atype));
    printf("xmlAttr_off_psvi=%zu\n", offsetof(xmlAttr, psvi));

    printf("sizeof_xmlNs=%zu\n", sizeof(xmlNs));
    printf("xmlNs_off_next=%zu\n", offsetof(xmlNs, next));
    printf("xmlNs_off_type=%zu\n", offsetof(xmlNs, type));
    printf("xmlNs_off_href=%zu\n", offsetof(xmlNs, href));
    printf("xmlNs_off_prefix=%zu\n", offsetof(xmlNs, prefix));
    printf("xmlNs_off__private=%zu\n", offsetof(xmlNs, _private));
    printf("xmlNs_off_context=%zu\n", offsetof(xmlNs, context));

    printf("sizeof_xmlError=%zu\n", sizeof(xmlError));
    printf("xmlError_off_domain=%zu\n", offsetof(xmlError, domain));
    printf("xmlError_off_code=%zu\n", offsetof(xmlError, code));
    printf("xmlError_off_message=%zu\n", offsetof(xmlError, message));
    printf("xmlError_off_level=%zu\n", offsetof(xmlError, level));
    printf("xmlError_off_file=%zu\n", offsetof(xmlError, file));
    printf("xmlError_off_line=%zu\n", offsetof(xmlError, line));
    printf("xmlError_off_str1=%zu\n", offsetof(xmlError, str1));
    printf("xmlError_off_str2=%zu\n", offsetof(xmlError, str2));
    printf("xmlError_off_str3=%zu\n", offsetof(xmlError, str3));
    printf("xmlError_off_int1=%zu\n", offsetof(xmlError, int1));
    printf("xmlError_off_int2=%zu\n", offsetof(xmlError, int2));
    printf("xmlError_off_ctxt=%zu\n", offsetof(xmlError, ctxt));
    printf("xmlError_off_node=%zu\n", offsetof(xmlError, node));

    printf("xmlFree_slot_addr=%p\n", (void *)&guest_xmlFree_slot);
    printf("xmlFree_slot_func=%p\n", (void *)guest_xmlFree_slot);
}

static xmlNode *find_child(xmlNode *p, const char *name) {
    for (xmlNode *c = p->children; c; c = c->next) {
        if (c->type == XML_ELEMENT_NODE && c->name && strcmp((const char *)c->name, name) == 0)
            return c;
    }
    return NULL;
}

static int run_ns_test(void) {
    xmlInitParser();
    const char *xml =
        "<?xml version=\"1.0\"?>\n"
        "<r:root xmlns:r=\"urn:test\" xmlns=\"urn:def\" attr=\"v1\">"
        "<child>中文文本</child><child2/></r:root>";
    xmlResetLastError();
    xmlDoc *doc = xmlReadMemory(xml, (int)strlen(xml), "mem://test.xml", "utf-8", XML_PARSE_NONET);
    CHECK(doc != NULL, "ns_parse_ok");
    if (!doc) return 1;

    xmlNode *root = xmlDocGetRootElement(doc);
    CHECK(root != NULL, "root_nonnull");
    if (!root) { xmlFreeDoc(doc); return 1; }
    const char *name = (const char *)root->name;
    const char *type_ok = (root->type == XML_ELEMENT_NODE) ? "yes" : "no";
    const char *href = (root->ns && root->ns->href) ? (const char *)root->ns->href : "(null)";
    const char *prefix = (root->ns && root->ns->prefix) ? (const char *)root->ns->prefix : "(null)";
    xmlNs *default_ns = root->nsDef ? root->nsDef->next : NULL;
    const char *def_href = (default_ns && default_ns->href) ? (const char *)default_ns->href : "(null)";
    printf("root_name=%s\nroot_type_is_element=%s\nns_href=%s\nns_prefix=%s\nnsDef_next_href=%s\ndoc_self=%d\n",
           name ? name : "(null)", type_ok, href, prefix, def_href, (root->doc == doc && doc->doc == doc));

    xmlNode *child = find_child(root, "child");
    const char *child_text = (child && child->children && child->children->type == XML_TEXT_NODE && child->children->content)
        ? (const char *)child->children->content : "(null)";
    printf("child_name=%s\nchild_text=%s\nchild_parent_is_root=%d\nchild_next_name=%s\n",
           child ? (const char *)child->name : "(null)", child_text,
           child && child->parent == root,
           (child && child->next && child->next->name) ? (const char *)child->next->name : "(null)");

    xmlChar *prop = xmlGetProp(root, (const xmlChar *)"attr");
    const char *prop_s = prop ? (const char *)prop : "(null)";
    int prop_ok = (prop && strcmp(prop_s, "v1") == 0);
    /* Free with guest_xmlFree slot wrapper (function-pointer variable semantics) */
    guest_xmlFree_slot(prop);

    /* Also verify dlsym("xmlFree") points to an xmlFreeFunc VARIABLE: dereference slot then call */
    void *sym_addr = dlsym(RTLD_DEFAULT, "xmlFree");
    int slot_call_ok = 0;
    xmlChar *prop2 = xmlGetProp(root, (const xmlChar *)"attr");
    if (sym_addr && prop2) {
        xmlFreeFunc *slot_ptr = (xmlFreeFunc *)sym_addr;
        xmlFreeFunc f = *slot_ptr;
        f(prop2);
        slot_call_ok = 1;
    }
    printf("xmlFree_dlsym_addr=%p (data slot; *slot is function pointer)\n", sym_addr);
    CHECK(prop_ok && slot_call_ok, "xmlGetProp_and_xmlFree_slot_free");

    int field_ok = (name && strcmp(name, "root") == 0 && root->type == XML_ELEMENT_NODE &&
                    strcmp(href, "urn:test") == 0 && strcmp(prefix, "r") == 0 &&
                    strcmp(def_href, "urn:def") == 0 && child &&
                    strcmp(child_text, "中文文本") == 0 && child->parent == root &&
                    root->doc == doc);
    CHECK(field_ok, "node_fields_and_ns_access");

    xmlFreeDoc(doc);

    /* Malformed XML */
    xmlResetLastError();
    const char *bad = "<r:root>\n  <unclosed>\n</r:root>\n";
    xmlDoc *bd = xmlReadMemory(bad, (int)strlen(bad), "mem://bad.xml", "utf-8", XML_PARSE_NONET);
    const xmlError *err = xmlGetLastError();
    int ecode = err ? err->code : 0;
    int eline = err ? err->line : -1;
    int edomain = err ? err->domain : 0;
    const char *emsg = (err && err->message) ? err->message : "(null)";
    /* strip newline for KV output */
    char clean_msg[256];
    snprintf(clean_msg, sizeof(clean_msg), "%s", emsg);
    for (char *p = clean_msg; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
    printf("bad_xml_doc_is_null=%d\nxmlGetLastError_nonnull=%d\nerr_code=%d\nerr_domain=%d\nerr_line=%d\nerr_msg=%s\n",
           bd == NULL, err != NULL, ecode, edomain, eline, clean_msg);
    if (bd) xmlFreeDoc(bd);
    CHECK(bd == NULL && err != NULL && ecode != 0 && eline >= 1, "malformed_error_reported");

    printf("FAILURES=%d\nRESULT=%s\n", failures, failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}

static int run_xxe_test(int port, const char *mode, const char *url_arg) {
    xmlInitParser();
    char xml[1024];
    char url_buf[600];
    if (url_arg && url_arg[0]) snprintf(url_buf, sizeof(url_buf), "%s", url_arg);
    else snprintf(url_buf, sizeof(url_buf), "http://127.0.0.1:%d/x", port);
    snprintf(xml, sizeof(xml), "<!DOCTYPE r [ <!ENTITY xxe SYSTEM \"%s\"> ]><r>&xxe;</r>", url_buf);
    int flags = 0;
    if (strcmp(mode, "nonet_noent_off") == 0) {
        flags = XML_PARSE_NONET; /* no XML_PARSE_NOENT */
    } else if (strcmp(mode, "nonet_noent_on") == 0) {
        flags = XML_PARSE_NONET | XML_PARSE_NOENT;
    } else if (strcmp(mode, "deny_loader_noent_on") == 0) {
        flags = XML_PARSE_NONET | XML_PARSE_NOENT;
        xmlSetExternalEntityLoader(deny_external_loader);
    } else if (strcmp(mode, "control_noent_no_nonet") == 0) {
        flags = XML_PARSE_NOENT; /* positive control: allow loopback fetch */
    } else {
        if (strncmp(mode, "file_", 5) != 0) {
            fprintf(stderr, "unknown xxe mode %s\n", mode);
            return 2;
        }
        if (strcmp(mode, "file_control_noent") == 0) flags = XML_PARSE_NOENT;
        else if (strcmp(mode, "file_nonet_noent_off") == 0) flags = XML_PARSE_NONET;
        else if (strcmp(mode, "file_nonet_noent_on") == 0) flags = XML_PARSE_NONET | XML_PARSE_NOENT;
        else if (strcmp(mode, "file_deny_loader_noent_on") == 0) {
            flags = XML_PARSE_NONET | XML_PARSE_NOENT;
            xmlSetExternalEntityLoader(deny_external_loader);
        } else {
            fprintf(stderr, "unknown file xxe mode %s\n", mode);
            return 2;
        }
    }
    xmlResetLastError();
    xmlDoc *doc = xmlReadMemory(xml, (int)strlen(xml), NULL, NULL, flags);
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
    xmlChar *content = root ? xmlNodeGetContent(root) : NULL;
    int substituted = (content && strstr((const char *)content, "CANARY_SECRET_") != NULL) ? 1 : 0;
    printf("xxe_mode=%s\ndoc_is_null=%d\ndeny_loader_calls=%d\nentity_substituted=%d\nroot_content_present=%d\n",
           mode, doc == NULL, deny_loader_calls, substituted, content != NULL);
    if (content) xmlFree(content);
    if (doc) xmlFreeDoc(doc);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "ns") == 0) {
        print_layouts();
        return run_ns_test();
    }
    if (argc >= 4 && strcmp(argv[1], "xxe") == 0) {
        return run_xxe_test(atoi(argv[2]), argv[3], argc >= 5 ? argv[4] : NULL);
    }
    fprintf(stderr, "usage: xml_probe ns | xml_probe xxe PORT MODE\n");
    return 2;
}
