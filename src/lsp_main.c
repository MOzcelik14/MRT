#include "common.h"
#include "token.h"
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "error.h"
#include "formatter.h"
#include "inspector.h"

/* Minimal pure-C JSON-RPC 2.0 Language Server for MRT (mrt-lsp) */

typedef struct LspDoc {
    char *uri;
    char *text;
} LspDoc;

static LspDoc *g_docs = NULL;
static size_t g_doc_count = 0;

static void lsp_send_json(const char *json) {
    size_t len = strlen(json);
    fprintf(stdout, "Content-Length: %zu\r\n\r\n%s", len, json);
    fflush(stdout);
}

static char *lsp_read_message(void) {
    char line[256];
    size_t content_length = 0;

    while (fgets(line, sizeof(line), stdin)) {
        if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) {
            break;
        }
        if (strncmp(line, "Content-Length:", 15) == 0) {
            content_length = (size_t)strtoul(line + 15, NULL, 10);
        }
    }

    if (content_length == 0) return NULL;
    char *body = (char *)mrt_malloc(content_length + 1);
    size_t got = fread(body, 1, content_length, stdin);
    if (got != content_length) {
        mrt_free(body);
        return NULL;
    }
    body[content_length] = '\0';
    return body;
}

/* Minimal JSON helpers */
static const char *json_find_value(const char *json, const char *key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != ':') return NULL;
    p++;
    while (*p && isspace((unsigned char)*p)) p++;
    return p;
}

static char *json_extract_string(const char *val_start) {
    if (!val_start || *val_start != '"') return NULL;
    val_start++;
    size_t cap = 64, len = 0;
    char *out = (char *)mrt_malloc(cap);
    for (const char *p = val_start; *p && *p != '"'; p++) {
        char ch = *p;
        if (ch == '\\' && p[1]) {
            p++;
            switch (*p) {
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                case '\\': ch = '\\'; break;
                case '"': ch = '"'; break;
                default: ch = *p; break;
            }
        }
        if (len + 2 > cap) {
            cap *= 2;
            out = (char *)mrt_realloc(out, cap);
        }
        out[len++] = ch;
    }
    out[len] = '\0';
    return out;
}

static char *json_escape(const char *s) {
    size_t cap = (s ? strlen(s) : 0) * 2 + 16;
    size_t len = 0;
    char *out = (char *)mrt_malloc(cap);
    for (const char *p = s; p && *p; p++) {
        const char *rep = NULL;
        char single[2] = {*p, '\0'};
        switch (*p) {
            case '\\': rep = "\\\\"; break;
            case '"':  rep = "\\\""; break;
            case '\n': rep = "\\n"; break;
            case '\r': rep = "\\r"; break;
            case '\t': rep = "\\t"; break;
            default:   rep = single; break;
        }
        size_t rl = strlen(rep);
        while (len + rl + 1 > cap) {
            cap *= 2;
            out = (char *)mrt_realloc(out, cap);
        }
        memcpy(out + len, rep, rl);
        len += rl;
    }
    out[len] = '\0';
    return out;
}

static void lsp_store_doc(const char *uri, const char *text) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) {
            mrt_free(g_docs[i].text);
            g_docs[i].text = mrt_strdup(text ? text : "");
            return;
        }
    }
    g_docs = (LspDoc *)mrt_realloc(g_docs, (g_doc_count + 1) * sizeof(LspDoc));
    g_docs[g_doc_count].uri = mrt_strdup(uri);
    g_docs[g_doc_count].text = mrt_strdup(text ? text : "");
    g_doc_count++;
}

static const char *lsp_get_doc(const char *uri) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) return g_docs[i].text;
    }
    return NULL;
}

static void lsp_remove_doc(const char *uri) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) {
            mrt_free(g_docs[i].uri);
            mrt_free(g_docs[i].text);
            g_docs[i] = g_docs[g_doc_count - 1];
            g_doc_count--;
            return;
        }
    }
}

static void lsp_publish_diagnostics(const char *uri, const char *text) {
    mrt_diagnostics_init();
    mrt_diagnostics_set_json_mode(true);

    const char *fname = (strncmp(uri, "file://", 7) == 0) ? uri + 7 : uri;
    Lexer lexer;
    lexer_init(&lexer, text, fname);
    TokenArray tokens = lexer_tokenize_all(&lexer);
    if (!lexer.had_error) {
        Parser parser;
        parser_init(&parser, tokens, text, fname);
        ASTNode *ast = parser_parse(&parser);
        if (ast) ast_free(ast);
        parser_free(&parser);
    } else {
        token_array_free(&tokens);
    }

    int count = mrt_diagnostics_count();
    char *esc_uri = json_escape(uri);
    size_t cap = 512 + (size_t)count * 256;
    char *msg = (char *)mrt_malloc(cap);
    size_t off = (size_t)snprintf(msg, cap,
        "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\","
        "\"params\":{\"uri\":\"%s\",\"diagnostics\":[", esc_uri);
    mrt_free(esc_uri);

    for (int i = 0; i < count; i++) {
        const MrtDiagnostic *d = mrt_diagnostics_get(i);
        int line = d->line > 0 ? d->line - 1 : 0;
        int col = d->column > 0 ? d->column - 1 : 0;
        char *esc_msg = json_escape(d->message);
        char item[512];
        int n = snprintf(item, sizeof(item),
            "%s{\"range\":{\"start\":{\"line\":%d,\"character\":%d},"
            "\"end\":{\"line\":%d,\"character\":%d}},"
            "\"severity\":1,\"source\":\"mrt\",\"message\":\"%s\"}",
            i > 0 ? "," : "", line, col, line, col + 1, esc_msg);
        mrt_free(esc_msg);
        while (off + (size_t)n + 16 > cap) {
            cap *= 2;
            msg = (char *)mrt_realloc(msg, cap);
        }
        memcpy(msg + off, item, (size_t)n);
        off += (size_t)n;
    }

    strcpy(msg + off, "]}}");
    lsp_send_json(msg);
    mrt_free(msg);
    mrt_diagnostics_set_json_mode(false);
    mrt_diagnostics_free();
}

static void lsp_send_completion(const char *id_raw) {
    static const char *items[] = {
        "var", "task", "give", "when", "otherwise", "repeat", "each", "in",
        "say", "yes", "no", "none", "and", "or", "not", "break", "continue", "use",
        "read", "typeOf", "length", "toText", "number", "toNumber", "clock",
        "append", "remove", "pop", "contains", "keys", "values", "range", "assert",
        "readFile", "writeFile", "appendFile", "fileExists",
        "upper", "lower", "trim", "split", "join", "replace", "startsWith", "endsWith", "slice",
        "abs", "floor", "ceil", "round", "sqrt", "pow", "min", "max"
    };
    size_t count = sizeof(items) / sizeof(items[0]);
    size_t cap = 4096;
    char *buf = (char *)mrt_malloc(cap);
    size_t off = (size_t)snprintf(buf, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", id_raw);
    for (size_t i = 0; i < count; i++) {
        int kind = (i < 18) ? 14 : 3; /* Keyword : Function */
        off += (size_t)snprintf(buf + off, cap - off,
            "%s{\"label\":\"%s\",\"kind\":%d}", i > 0 ? "," : "", items[i], kind);
    }
    strcpy(buf + off, "]}");
    lsp_send_json(buf);
    mrt_free(buf);
}

static void lsp_send_formatting(const char *id_raw, const char *uri) {
    const char *text = lsp_get_doc(uri);
    if (!text) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", id_raw);
        lsp_send_json(resp);
        return;
    }

    mrt_diagnostics_init();
    mrt_diagnostics_set_json_mode(true);
    Lexer lexer;
    lexer_init(&lexer, text, uri);
    TokenArray tokens = lexer_tokenize_all(&lexer);
    ASTNode *ast = NULL;
    if (!lexer.had_error) {
        Parser parser;
        parser_init(&parser, tokens, text, uri);
        ast = parser_parse(&parser);
        parser_free(&parser);
    } else {
        token_array_free(&tokens);
    }
    mrt_diagnostics_set_json_mode(false);
    mrt_diagnostics_free();

    if (!ast) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", id_raw);
        lsp_send_json(resp);
        return;
    }

    char *formatted = mrt_format_ast(ast);
    ast_free(ast);
    if (!formatted) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", id_raw);
        lsp_send_json(resp);
        return;
    }

    int end_line = 0;
    for (const char *p = text; *p; p++) {
        if (*p == '\n') end_line++;
    }
    char *esc = json_escape(formatted);
    mrt_free(formatted);

    size_t rcap = strlen(esc) + 256;
    char *resp = (char *)mrt_malloc(rcap);
    snprintf(resp, rcap,
        "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[{\"range\":{\"start\":{\"line\":0,\"character\":0},"
        "\"end\":{\"line\":%d,\"character\":10000}},\"newText\":\"%s\"}]}",
        id_raw, end_line + 1, esc);
    mrt_free(esc);
    lsp_send_json(resp);
    mrt_free(resp);
}

static void lsp_send_symbols(const char *id_raw, const char *uri) {
    const char *text = lsp_get_doc(uri);
    if (!text) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", id_raw);
        lsp_send_json(resp);
        return;
    }

    mrt_diagnostics_init();
    mrt_diagnostics_set_json_mode(true);
    Lexer lexer;
    lexer_init(&lexer, text, uri);
    TokenArray tokens = lexer_tokenize_all(&lexer);
    ASTNode *ast = NULL;
    if (!lexer.had_error) {
        Parser parser;
        parser_init(&parser, tokens, text, uri);
        ast = parser_parse(&parser);
        parser_free(&parser);
    } else {
        token_array_free(&tokens);
    }
    mrt_diagnostics_set_json_mode(false);
    mrt_diagnostics_free();

    if (!ast) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[]}", id_raw);
        lsp_send_json(resp);
        return;
    }

    MrtSymbolList list;
    mrt_symbol_list_init(&list);
    mrt_inspect_ast(ast, &list);
    ast_free(ast);

    size_t cap = 256 + list.count * 256;
    char *buf = (char *)mrt_malloc(cap);
    size_t off = (size_t)snprintf(buf, cap, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":[", id_raw);
    for (size_t i = 0; i < list.count; i++) {
        MrtSymbol *s = &list.symbols[i];
        int kind = (strcmp(s->kind, "task") == 0) ? 12 : 13; /* Function : Variable */
        int ln = s->line > 0 ? s->line - 1 : 0;
        char *en = json_escape(s->name);
        off += (size_t)snprintf(buf + off, cap - off,
            "%s{\"name\":\"%s\",\"kind\":%d,"
            "\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":0}},"
            "\"selectionRange\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":0}}}",
            i > 0 ? "," : "", en, kind, ln, ln, ln, ln);
        mrt_free(en);
    }
    strcpy(buf + off, "]}");
    mrt_symbol_list_free(&list);
    lsp_send_json(buf);
    mrt_free(buf);
}

int main(void) {
    bool running = true;

    while (running) {
        char *msg = lsp_read_message();
        if (!msg) break;

        const char *method_v = json_find_value(msg, "method");
        char *method = json_extract_string(method_v);

        const char *id_v = json_find_value(msg, "id");
        char id_raw[64] = "null";
        if (id_v) {
            size_t i = 0;
            while (id_v[i] && id_v[i] != ',' && id_v[i] != '}' && !isspace((unsigned char)id_v[i]) && i < 63) {
                id_raw[i] = id_v[i];
                i++;
            }
            id_raw[i] = '\0';
        }

        if (method) {
            if (strcmp(method, "initialize") == 0) {
                char resp[512];
                snprintf(resp, sizeof(resp),
                    "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{"
                    "\"serverInfo\":{\"name\":\"mrt-lsp\",\"version\":\"%s\"},"
                    "\"capabilities\":{"
                    "\"textDocumentSync\":1,"
                    "\"completionProvider\":{\"triggerCharacters\":[\".\"]},"
                    "\"documentFormattingProvider\":true,"
                    "\"documentSymbolProvider\":true"
                    "}}}", id_raw, MRT_VERSION);
                lsp_send_json(resp);
            } else if (strcmp(method, "shutdown") == 0) {
                char resp[128];
                snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", id_raw);
                lsp_send_json(resp);
            } else if (strcmp(method, "exit") == 0) {
                running = false;
            } else if (strcmp(method, "textDocument/didOpen") == 0) {
                char *uri = json_extract_string(json_find_value(msg, "uri"));
                char *text = json_extract_string(json_find_value(msg, "text"));
                if (uri && text) {
                    lsp_store_doc(uri, text);
                    lsp_publish_diagnostics(uri, text);
                }
                mrt_free(uri);
                mrt_free(text);
            } else if (strcmp(method, "textDocument/didChange") == 0) {
                char *uri = json_extract_string(json_find_value(msg, "uri"));
                const char *changes = json_find_value(msg, "contentChanges");
                char *text = changes ? json_extract_string(json_find_value(changes, "text")) : NULL;
                if (uri && text) {
                    lsp_store_doc(uri, text);
                    lsp_publish_diagnostics(uri, text);
                }
                mrt_free(uri);
                mrt_free(text);
            } else if (strcmp(method, "textDocument/didClose") == 0) {
                char *uri = json_extract_string(json_find_value(msg, "uri"));
                if (uri) lsp_remove_doc(uri);
                mrt_free(uri);
            } else if (strcmp(method, "textDocument/completion") == 0) {
                lsp_send_completion(id_raw);
            } else if (strcmp(method, "textDocument/formatting") == 0) {
                char *uri = json_extract_string(json_find_value(msg, "uri"));
                if (uri) lsp_send_formatting(id_raw, uri);
                mrt_free(uri);
            } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
                char *uri = json_extract_string(json_find_value(msg, "uri"));
                if (uri) lsp_send_symbols(id_raw, uri);
                mrt_free(uri);
            } else if (id_v) {
                char resp[128];
                snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":null}", id_raw);
                lsp_send_json(resp);
            }
            mrt_free(method);
        }

        mrt_free(msg);
    }

    for (size_t i = 0; i < g_doc_count; i++) {
        mrt_free(g_docs[i].uri);
        mrt_free(g_docs[i].text);
    }
    mrt_free(g_docs);
    return 0;
}
