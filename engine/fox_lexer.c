/**
 * FoxVC Native Pure C Lexer (fox_lexer.c)
 * Ultra-fast zero-allocation scanner for FoxVC source code.
 */

#include "fox_core.h"

void fox_lexer_init(FoxLexer* lex, const char* source) {
    lex->src = source ? source : "";
    lex->pos = 0;
    lex->line = 1;
    lex->col = 1;
    memset(&lex->cur, 0, sizeof(FoxToken));
    memset(&lex->prev, 0, sizeof(FoxToken));
    fox_lex_advance(lex);
}

static void skip_whitespace_and_comments(FoxLexer* lex) {
    while (lex->src[lex->pos]) {
        char c = lex->src[lex->pos];

        /* Whitespace (excluding newlines) */
        if (c == ' ' || c == '\t' || c == '\r') {
            lex->pos++;
            lex->col++;
            continue;
        }

        /* Comments: # or // */
        if (c == '#' || (c == '/' && lex->src[lex->pos + 1] == '/')) {
            while (lex->src[lex->pos] && lex->src[lex->pos] != '\n') {
                lex->pos++;
            }
            continue;
        }

        break;
    }
}

void fox_lex_advance(FoxLexer* lex) {
    lex->prev = lex->cur;
    skip_whitespace_and_comments(lex);

    if (!lex->src[lex->pos]) {
        lex->cur.type = TOK_EOF;
        lex->cur.text[0] = '\0';
        lex->cur.line = lex->line;
        lex->cur.col = lex->col;
        return;
    }

    char c = lex->src[lex->pos];
    lex->cur.line = lex->line;
    lex->cur.col = lex->col;
    lex->cur.text[0] = '\0';
    lex->cur.num_val = 0.0;

    /* Newline */
    if (c == '\n') {
        lex->pos++;
        lex->line++;
        lex->col = 1;
        lex->cur.type = TOK_NEWLINE;
        fox_copy_str(lex->cur.text, "\\n", sizeof(lex->cur.text));
        return;
    }

    /* Number literal (Integers, Floats, Scientific notation) */
    if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)lex->src[lex->pos + 1]))) {
        char* end = NULL;
        lex->cur.num_val = strtod(&lex->src[lex->pos], &end);
        int len = (int)(end - &lex->src[lex->pos]);
        if (len > 0) {
            int copy_len = len < FOX_MAX_STR_LEN ? len : FOX_MAX_STR_LEN - 1;
            memcpy(lex->cur.text, &lex->src[lex->pos], (size_t)copy_len);
            lex->cur.text[copy_len] = '\0';
            lex->pos += len;
            lex->col += len;
        } else {
            lex->pos++;
            lex->col++;
        }
        lex->cur.type = TOK_NUMBER;
        return;
    }

    /* String literal */
    if (c == '"' || c == '\'') {
        char quote = c;
        lex->pos++;
        lex->col++;
        int p = 0;
        while (lex->src[lex->pos] && lex->src[lex->pos] != quote) {
            if (lex->src[lex->pos] == '\\' && lex->src[lex->pos + 1]) {
                lex->pos++;
                lex->col++;
                char esc = lex->src[lex->pos++];
                lex->col++;
                char ch = esc;
                if (esc == 'n') ch = '\n';
                else if (esc == 't') ch = '\t';
                else if (esc == 'r') ch = '\r';
                else if (esc == '\\') ch = '\\';
                else if (esc == '"') ch = '"';
                else if (esc == '\'') ch = '\'';
                if (p < FOX_MAX_STR_LEN - 1) lex->cur.text[p++] = ch;
            } else {
                if (lex->src[lex->pos] == '\n') {
                    lex->line++;
                    lex->col = 1;
                } else {
                    lex->col++;
                }
                char ch = lex->src[lex->pos++];
                if (p < FOX_MAX_STR_LEN - 1) lex->cur.text[p++] = ch;
            }
        }
        if (lex->src[lex->pos] == quote) {
            lex->pos++;
            lex->col++;
        }
        lex->cur.text[p] = '\0';
        lex->cur.type = TOK_STRING;
        return;
    }

    /* Identifiers and 25 Canonical Keywords */
    if (isalpha((unsigned char)c) || c == '_') {
        int p = 0;
        while (isalnum((unsigned char)lex->src[lex->pos]) || lex->src[lex->pos] == '_') {
            char ch = lex->src[lex->pos++];
            lex->col++;
            if (p < FOX_MAX_STR_LEN - 1) lex->cur.text[p++] = ch;
        }
        lex->cur.text[p] = '\0';

        if (strcmp(lex->cur.text, "lock") == 0)           lex->cur.type = TOK_KW_LOCK;
        else if (strcmp(lex->cur.text, "shift") == 0)      lex->cur.type = TOK_KW_SHIFT;
        else if (strcmp(lex->cur.text, "act") == 0)        lex->cur.type = TOK_KW_ACT;
        else if (strcmp(lex->cur.text, "emit") == 0)       lex->cur.type = TOK_KW_EMIT;
        else if (strcmp(lex->cur.text, "say") == 0)        lex->cur.type = TOK_KW_SAY;
        else if (strcmp(lex->cur.text, "ask") == 0)        lex->cur.type = TOK_KW_ASK;
        else if (strcmp(lex->cur.text, "pick") == 0)       lex->cur.type = TOK_KW_PICK;
        else if (strcmp(lex->cur.text, "alt") == 0)        lex->cur.type = TOK_KW_ALT;
        else if (strcmp(lex->cur.text, "otherwise") == 0)  lex->cur.type = TOK_KW_OTHERWISE;
        else if (strcmp(lex->cur.text, "pulse") == 0)      lex->cur.type = TOK_KW_PULSE;
        else if (strcmp(lex->cur.text, "cycle") == 0)      lex->cur.type = TOK_KW_CYCLE;
        else if (strcmp(lex->cur.text, "spin") == 0)       lex->cur.type = TOK_KW_SPIN;
        else if (strcmp(lex->cur.text, "halt") == 0)       lex->cur.type = TOK_KW_HALT;
        else if (strcmp(lex->cur.text, "skip") == 0)       lex->cur.type = TOK_KW_SKIP;
        else if (strcmp(lex->cur.text, "guard") == 0)      lex->cur.type = TOK_KW_GUARD;
        else if (strcmp(lex->cur.text, "trap") == 0)       lex->cur.type = TOK_KW_TRAP;
        else if (strcmp(lex->cur.text, "fuse") == 0)       lex->cur.type = TOK_KW_FUSE;
        else if (strcmp(lex->cur.text, "pack") == 0)       lex->cur.type = TOK_KW_PACK;
        else if (strcmp(lex->cur.text, "mold") == 0)       lex->cur.type = TOK_KW_MOLD;
        else if (strcmp(lex->cur.text, "blank") == 0)      lex->cur.type = TOK_KW_BLANK;
        else if (strcmp(lex->cur.text, "aye") == 0)        lex->cur.type = TOK_KW_AYE;
        else if (strcmp(lex->cur.text, "nay") == 0)        lex->cur.type = TOK_KW_NAY;
        else if (strcmp(lex->cur.text, "also") == 0)       lex->cur.type = TOK_KW_ALSO;
        else if (strcmp(lex->cur.text, "either") == 0)     lex->cur.type = TOK_KW_EITHER;
        else if (strcmp(lex->cur.text, "deny") == 0)       lex->cur.type = TOK_KW_DENY;
        else lex->cur.type = TOK_IDENT;
        return;
    }

    /* Operators & Multi-character Symbols */
    lex->pos++;
    lex->col++;
    lex->cur.text[0] = c;
    lex->cur.text[1] = '\0';

    if (c == '=') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_EQEQ;
            fox_copy_str(lex->cur.text, "==", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_EQUAL;
        }
    } else if (c == '!') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_NOTEQ;
            fox_copy_str(lex->cur.text, "!=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_KW_DENY;
        }
    } else if (c == '<') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_LTEQ;
            fox_copy_str(lex->cur.text, "<=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_LT;
        }
    } else if (c == '>') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_GTEQ;
            fox_copy_str(lex->cur.text, ">=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_GT;
        }
    } else if (c == '-') {
        if (lex->src[lex->pos] == '>') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_ARROW;
            fox_copy_str(lex->cur.text, "->", sizeof(lex->cur.text));
        } else if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_MINUS_EQ;
            fox_copy_str(lex->cur.text, "-=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_MINUS;
        }
    } else if (c == '+') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_PLUS_EQ;
            fox_copy_str(lex->cur.text, "+=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_PLUS;
        }
    } else if (c == '*') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_STAR_EQ;
            fox_copy_str(lex->cur.text, "*=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_STAR;
        }
    } else if (c == '/') {
        if (lex->src[lex->pos] == '=') {
            lex->pos++; lex->col++;
            lex->cur.type = TOK_SLASH_EQ;
            fox_copy_str(lex->cur.text, "/=", sizeof(lex->cur.text));
        } else {
            lex->cur.type = TOK_SLASH;
        }
    } else if (c == '%') {
        lex->cur.type = TOK_PERCENT;
    } else if (c == '(') {
        lex->cur.type = TOK_LPAREN;
    } else if (c == ')') {
        lex->cur.type = TOK_RPAREN;
    } else if (c == '[') {
        lex->cur.type = TOK_LBRACKET;
    } else if (c == ']') {
        lex->cur.type = TOK_RBRACKET;
    } else if (c == '{') {
        lex->cur.type = TOK_LBRACE;
    } else if (c == '}') {
        lex->cur.type = TOK_RBRACE;
    } else if (c == ',') {
        lex->cur.type = TOK_COMMA;
    } else if (c == ':') {
        lex->cur.type = TOK_COLON;
    } else if (c == '.') {
        lex->cur.type = TOK_DOT;
    } else {
        lex->cur.type = TOK_IDENT;
    }
}

const char* fox_token_name(FoxTokenType type) {
    switch (type) {
        case TOK_EOF: return "EOF";
        case TOK_NEWLINE: return "NEWLINE";
        case TOK_NUMBER: return "NUMBER";
        case TOK_STRING: return "STRING";
        case TOK_IDENT: return "IDENT";
        case TOK_KW_LOCK: return "lock";
        case TOK_KW_SHIFT: return "shift";
        case TOK_KW_ACT: return "act";
        case TOK_KW_EMIT: return "emit";
        case TOK_KW_SAY: return "say";
        case TOK_KW_ASK: return "ask";
        case TOK_KW_PICK: return "pick";
        case TOK_KW_ALT: return "alt";
        case TOK_KW_OTHERWISE: return "otherwise";
        case TOK_KW_PULSE: return "pulse";
        case TOK_KW_CYCLE: return "cycle";
        case TOK_KW_SPIN: return "spin";
        case TOK_KW_HALT: return "halt";
        case TOK_KW_SKIP: return "skip";
        case TOK_KW_GUARD: return "guard";
        case TOK_KW_TRAP: return "trap";
        case TOK_KW_FUSE: return "fuse";
        case TOK_KW_PACK: return "pack";
        case TOK_KW_MOLD: return "mold";
        case TOK_KW_BLANK: return "blank";
        case TOK_KW_AYE: return "aye";
        case TOK_KW_NAY: return "nay";
        case TOK_KW_ALSO: return "also";
        case TOK_KW_EITHER: return "either";
        case TOK_KW_DENY: return "deny";
        case TOK_EQUAL: return "=";
        case TOK_PLUS_EQ: return "+=";
        case TOK_MINUS_EQ: return "-=";
        case TOK_STAR_EQ: return "*=";
        case TOK_SLASH_EQ: return "/=";
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_PERCENT: return "%";
        case TOK_EQEQ: return "==";
        case TOK_NOTEQ: return "!=";
        case TOK_LT: return "<";
        case TOK_LTEQ: return "<=";
        case TOK_GT: return ">";
        case TOK_GTEQ: return ">=";
        case TOK_ARROW: return "->";
        case TOK_LPAREN: return "(";
        case TOK_RPAREN: return ")";
        case TOK_LBRACKET: return "[";
        case TOK_RBRACKET: return "]";
        case TOK_LBRACE: return "{";
        case TOK_RBRACE: return "}";
        case TOK_COMMA: return ",";
        case TOK_COLON: return ":";
        case TOK_DOT: return ".";
        default: return "UNKNOWN";
    }
}
