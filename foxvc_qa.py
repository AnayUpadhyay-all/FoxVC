#!/usr/bin/env python3
"""
FoxVC Offline Deterministic Knowledge Base Q&A CLI (Zero External AI).
Understands natural questions over FOXVC_KNOWLEDGE_BASE.md using offline
tokenization, light stemming, technical synonym expansion, BM25 ranking,
symbol matching, and grounded extractive passage selection.
"""

import argparse
import math
import os
import re
import sys

try:
    import readline  # noqa: F401 - enables arrow-key history in interactive TTY
except ImportError:
    pass

DEFAULT_DOC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "FOXVC_KNOWLEDGE_BASE.md")

STOPWORDS = frozenset({
    "a", "about", "all", "am", "an", "and", "any", "are", "as", "at", "be",
    "because", "been", "being", "between", "both", "but", "by", "can", "could",
    "did", "do", "does", "doing", "done", "each", "even", "explain", "few",
    "file", "find", "for", "from", "get", "give", "had", "has", "have",
    "having", "he", "her", "here", "hers", "him", "his", "how", "i", "if",
    "in", "into", "is", "it", "its", "just", "know", "like", "make", "many",
    "me", "more", "most", "much", "must", "my", "no", "not", "now", "of",
    "off", "on", "only", "or", "other", "our", "out", "over", "own", "please",
    "question", "really", "say", "see", "she", "should", "show", "so", "some",
    "such", "tell", "than", "that", "the", "their", "them", "then", "there",
    "these", "they", "this", "those", "through", "to", "too", "type", "under",
    "until", "up", "use", "used", "using", "very", "want", "was", "we",
    "were", "what", "when", "where", "which", "while", "who", "whom", "why",
    "will", "with", "work", "works", "would", "you", "your",
})

GREETINGS = frozenset({"hi", "hello", "hey", "yo", "hola", "namaste", "sup", "hii", "helo"})
THANKS = frozenset({"thanks", "thank", "thx", "ty"})
SHORT_TECH_TOKENS = frozenset({"c", "vm", "ai", "db", "io", "os"})
CODE_INTENT_WORDS = frozenset({"write", "code", "snippet", "sample", "program", "script", "example", "examples"})
DOMAIN_WORDS = frozenset({"foxvc", "language", "lang"})

# Maps everyday programming terms/questions to FoxVC's 25-keyword and C internals vocabulary.
SYNONYMS = {
    "alias": ["also", "either", "recover", "otherwise"],
    "allocator": ["arena", "arena_alloc", "8mb", "standby", "64mb"],
    "android": ["install_android.sh", "termux", "clang"],
    "aot": ["fox_codegen.c", "build", "emit-c", "c99", "standalone"],
    "api": ["shelves", "dispatch_native", "archive"],
    "array": ["pack", "op_pack_new", "op_pack_get", "op_pack_set", "len"],
    "assert": ["guard", "op_guard"],
    "async": ["spawn", "awaittask", "system.py"],
    "binary": ["build", "fox_codegen.c", "standalone", "84kb", "bin/foxvc"],
    "bool": ["aye", "nay"],
    "boolean": ["aye", "nay", "also", "either", "deny"],
    "branch": ["pick", "alt", "otherwise"],
    "break": ["halt"],
    "browser": ["wasm_bridge.c", "webassembly", "playground", "emscripten"],
    "build": ["makefile", "install.bat", "install.sh", "fox_codegen.c"],
    "bytecode": ["fox_opcode_list", "inst", "foxvm.c", "opcodes"],
    "c": ["fox_core.h", "foxvm.c", "fox_parser.c", "fox_codegen.c"],
    "catch": ["trap", "otherwise", "op_setup_trap"],
    "class": ["mold", "pack", "foxobject"],
    "compare": ["comparison", "limitations", "vs"],
    "compile": ["fox_compile_source", "fox_transpile_to_c", "build", "makefile"],
    "compiler": ["fox_parser.c", "fox_codegen.c", "fox_lexer.c"],
    "cond": ["pick", "alt", "otherwise"],
    "condition": ["pick", "alt", "otherwise", "spin"],
    "conditional": ["pick", "alt", "otherwise"],
    "const": ["lock", "fox_max_consts", "num_consts"],
    "constant": ["lock", "num_consts", "str_consts"],
    "continue": ["skip"],
    "crash": ["panic", "guard", "trap", "g_vm_last_error"],
    "create": ["build", "pack", "act", "mold"],
    "database": ["db.py", "sqlite", "dbopen", "dbquery", "archive"],
    "db": ["db.py", "sqlite", "dbopen", "dbquery", "archive"],
    "def": ["act", "emit"],
    "dict": ["pack", "foxobject", "op_build_pack", "member"],
    "dictionary": ["pack", "foxobject", "op_build_pack"],
    "difference": ["limitations", "comparison", "vs", "caveat"],
    "diff": ["limitations", "comparison", "vs"],
    "draw": ["raylib", "drawbox", "drawcircle", "drawline", "graphics"],
    "editor": ["vscode", "extension", "codemirror"],
    "elif": ["alt"],
    "else": ["otherwise", "alt"],
    "error": ["trap", "guard", "g_vm_last_error", "pitfalls"],
    "exception": ["trap", "otherwise", "op_setup_trap", "guard"],
    "exe": ["install.bat", "build", "msvc", "a.exe"],
    "executable": ["build", "fox_codegen.c", "bin/foxvc"],
    "exit": ["halt", "emit", "guard"],
    "export": ["emit", "fuse"],
    "extension": [".fox", ".fvc", "vscode", "foxvc-vscode"],
    "fail": ["guard", "trap", "g_vm_last_error"],
    "false": ["nay", "0.0"],
    "fast": ["benchmark", "60x", "startup", "aot", "latency"],
    "for": ["cycle", "spin", "loop"],
    "format": ["foxvc_vscode", "fmt", "formatter.py"],
    "freeze": ["step_limit", "runaway", "ceiling", "trap"],
    "func": ["act", "emit", "op_call", "op_return"],
    "function": ["act", "emit", "op_call", "op_return", "foxfuncdef"],
    "game": ["raylib", "pulse", "drawbox", "openwindow"],
    "gc": ["arena", "reset_memory_arena", "malloc"],
    "graphics": ["raylib", "fox_enable_raylib", "openwindow", "drawcircle"],
    "hang": ["step_limit", "runaway", "ceiling"],
    "heap": ["arena", "primary_arena_size", "64mb", "allocate_pack"],
    "http": ["net.py", "httpserver", "httpget", "archive"],
    "ide": ["vscode", "extension", "foxvc-vscode"],
    "if": ["pick", "alt", "otherwise"],
    "import": ["fuse"],
    "index": ["op_pack_get", "op_pack_set", "negative"],
    "infinite": ["step_limit", "runaway", "ceiling", "tco"],
    "input": ["ask", "op_ask", "stdin"],
    "install": ["install.sh", "install.bat", "install_android.sh", "makefile"],
    "instruction": ["opcodes", "fox_opcode_list", "inst"],
    "interpreter": ["foxvm.c", "archive", "interpreter.py"],
    "json": ["data.py", "file.py", "jsonparse", "jsonstringify"],
    "keyword": ["25", "lexicon", "tok_kw_lock", "fox_lexer.c"],
    "keywords": ["25", "lexicon", "fox_lexer.c"],
    "leak": ["arena", "reset_memory_arena", "ceiling", "64mb"],
    "legacy": ["archive", "python_prototype", "shelves"],
    "length": ["len", "op_pack_len"],
    "library": ["shelves", "dispatch_native", "archive"],
    "limit": ["fox_max_regs", "fox_max_vars", "fox_max_bytecode", "step_limit", "ceiling"],
    "limits": ["fox_max_regs", "fox_max_vars", "fox_max_bytecode", "step_limit", "ceiling"],
    "linux": ["makefile", "install.sh", "gcc"],
    "list": ["pack", "op_pack_new", "op_pack_get", "len"],
    "loop": ["cycle", "spin", "pulse", "halt", "skip"],
    "loops": ["cycle", "spin", "pulse", "halt", "skip"],
    "mac": ["install.sh", "clang", "makefile"],
    "macos": ["install.sh", "clang", "makefile"],
    "math": ["op_sin", "op_cos", "op_sqrt", "op_round", "dispatch_native"],
    "memory": ["arena", "8mb", "64mb", "standby", "fox_max_regs"],
    "method": ["act", "op_bind_call", "member"],
    "module": ["fuse", "modules.py"],
    "mutable": ["shift"],
    "nil": ["blank"],
    "none": ["blank"],
    "not": ["deny", "!"],
    "null": ["blank"],
    "number": ["strtod", "double", "tok_number"],
    "object": ["pack", "foxobject", "mold", "op_build_pack"],
    "opcode": ["fox_opcode_list", "op_load_const", "op_call"],
    "opcodes": ["fox_opcode_list", "45", "op_load_const"],
    "operator": ["binop_info", "precedence", "also", "either", "deny"],
    "operators": ["binop_info", "precedence", "also", "either", "deny"],
    "output": ["say", "op_print", "op_print_raw"],
    "overflow": ["tco", "is_tail_call", "fox_max_call_stack", "64mb"],
    "package": ["fuse", "shelves"],
    "panic": ["guard", "op_guard", "trap"],
    "parser": ["fox_parser.c", "parse_statement", "parse_binary"],
    "performance": ["benchmark", "60x", "46x", "latency", "aot"],
    "print": ["say", "op_print", "op_print_raw"],
    "python": ["archive", "python_prototype", "benchmark", "shelves"],
    "ram": ["arena", "8mb", "64mb", "standby"],
    "read": ["ask", "file.py", "readfile"],
    "record": ["pack", "mold", "foxobject"],
    "recover": ["otherwise", "trap"],
    "recursion": ["tco", "is_tail_call", "op_call", "vars", "fastfib"],
    "recursive": ["tco", "is_tail_call", "op_call", "vars"],
    "register": ["fox_max_regs", "alloc_reg", "256"],
    "registers": ["fox_max_regs", "alloc_reg", "256"],
    "return": ["emit", "op_return", "op_emit"],
    "run": ["foxvc_cli.c", "run_bytecode", "foxvm.c"],
    "sandbox": ["wasm_bridge.c", "step_limit", "securitypolicy", "archive"],
    "server": ["net.py", "httpserver", "archive"],
    "size": ["84kb", "26kb", "8mb", "64mb", "fox_max_bytecode"],
    "slow": ["benchmark", "python", "aot"],
    "speed": ["benchmark", "60x", "latency", "aot", "startup"],
    "sqlite": ["db.py", "dbopen", "dbquery", "archive"],
    "stack": ["tco", "is_tail_call", "fox_max_call_stack", "16384", "2048"],
    "startup": ["benchmark", "4.3ms", "cold-start", "python"],
    "stdlib": ["shelves", "dispatch_native", "archive"],
    "stop": ["halt", "step_limit", "ceiling", "guard"],
    "string": ["tok_string", "reg_str_idx", "var_str_idx", "str_consts", "512"],
    "strings": ["tok_string", "reg_str_idx", "var_str_idx", "512"],
    "struct": ["mold", "pack", "foxobject", "op_build_pack"],
    "syntax": ["25", "keywords", "grammar", "pitfalls", "punctuation"],
    "tail": ["tco", "is_tail_call", "op_call", "op_return"],
    "tco": ["is_tail_call", "op_call", "op_return", "tailcountdown", "stack"],
    "termux": ["install_android.sh", "android", "clang"],
    "test": ["run_tests.sh", "foxvc test", "native_test_suite.fox"],
    "tests": ["run_tests.sh", "foxvc test", "native_test_suite.fox"],
    "time": ["op_get_time", "pulse", "0.016", "fox_time"],
    "token": ["fox_lexer.c", "foxtokentype", "tok_kw_lock"],
    "transpile": ["fox_codegen.c", "emit-c", "build", "c99"],
    "true": ["aye", "1.0"],
    "try": ["trap", "otherwise", "op_setup_trap"],
    "var": ["lock", "shift", "get_var_index", "fox_max_vars"],
    "variable": ["lock", "shift", "vars", "fox_max_vars"],
    "variables": ["lock", "shift", "vars", "fox_max_vars"],
    "version": ["0.7.1-titan", "2.0.0", "foxvc_version_string"],
    "vm": ["foxvm.c", "run_bytecode", "opcodes", "arena"],
    "vscode": ["foxvc-vscode", "package.json", "extension.js"],
    "wasm": ["wasm_bridge.c", "emscripten", "step_limit", "playground"],
    "web": ["wasm_bridge.c", "index.html", "app.js", "playground"],
    "webassembly": ["wasm_bridge.c", "emscripten", "foxvm.wasm"],
    "while": ["spin", "loop"],
    "windows": ["install.bat", "cl", "mingw", "msvc", "_win32"],
    "why": ["pitfalls", "recommend", "llms.txt", "limitations"],
}


def stem_word(word: str) -> str:
    """Light suffix stripping so plurals and verb inflections match cleanly."""
    if len(word) <= 4:
        return word
    for suffix, min_root in (
        ("ization", 4), ("ation", 4), ("ments", 4), ("ment", 4),
        ("ness", 4), ("ing", 4), ("ers", 3), ("ies", 3),
        ("ed", 4), ("es", 4), ("ly", 4), ("s", 4),
    ):
        if word.endswith(suffix) and len(word) - len(suffix) >= min_root:
            root = word[:-len(suffix)]
            return root + ("y" if suffix == "ies" else "")
    return word


def tokenize(text: str, keep_stopwords: bool = False) -> list[str]:
    """Extract normalized tokens, sub-tokens from snake/camel identifiers, and stems."""
    out: list[str] = []
    # Split camelCase first while preserving full identifiers via raw matches.
    raw_terms = re.findall(r"[A-Za-z0-9_./+-]+", text)
    for raw in raw_terms:
        low = raw.lower().strip(".,:;!?\"'()[]{}")
        if not low:
            continue
        if keep_stopwords or low not in STOPWORDS:
            out.append(low)
            stemmed = stem_word(low)
            if stemmed != low:
                out.append(stemmed)
        # Expand snake_case / path / hyphen / camelCase parts
        camel_split = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", raw).lower()
        for part in re.split(r"[_\-./]+", camel_split):
            if part and len(part) >= 2 and (keep_stopwords or part not in STOPWORDS):
                if part != low:
                    out.append(part)
                    st = stem_word(part)
                    if st != part:
                        out.append(st)
    return out


class Section:
    def __init__(self, title: str, breadcrumb: str, body: str, start_line: int, end_line: int):
        self.title = title
        self.breadcrumb = breadcrumb
        self.body = body.strip()
        self.start_line = start_line
        self.end_line = end_line
        self.lower_title = title.lower()
        self.lower_crumb = breadcrumb.lower()
        self.lower_body = self.body.lower()
        self.title_tokens = tokenize(self.lower_title)
        self.tokens = self.title_tokens * 2 + tokenize(self.body)
        self.tf: dict[str, int] = {}
        for tok in self.tokens:
            self.tf[tok] = self.tf.get(tok, 0) + 1
        self.length = max(len(self.tokens), 1)
        self.blocks = split_blocks(self.body)


def split_blocks(body: str) -> list[str]:
    """Split a Markdown section body into logical blocks without breaking fenced code."""
    blocks: list[str] = []
    cur: list[str] = []
    in_fence = False
    for line in body.splitlines():
        stripped = line.strip()
        if stripped.startswith("```"):
            in_fence = not in_fence
            cur.append(line)
            if not in_fence:
                blocks.append("\n".join(cur).strip())
                cur = []
            continue
        if not in_fence and not stripped:
            if cur:
                blocks.append("\n".join(cur).strip())
                cur = []
        else:
            cur.append(line)
    if cur:
        blocks.append("\n".join(cur).strip())
    return [b for b in blocks if b and not b.startswith("Topics:") and b != "---"]


def parse_knowledge_file(path: str) -> list[Section]:
    """Parse Markdown file into searchable heading-scoped sections."""
    with open(path, "r", encoding="utf-8") as fh:
        lines = fh.read().splitlines()

    sections: list[Section] = []
    heading_stack: list[tuple[int, str]] = []
    cur_title = os.path.basename(path)
    cur_crumb = cur_title
    cur_start = 1
    buf: list[str] = []
    in_fence = False

    def flush(end_line: int) -> None:
        text = "\n".join(buf).strip()
        if text:
            sections.append(Section(cur_title, cur_crumb, text, cur_start, end_line))

    for idx, line in enumerate(lines, start=1):
        if line.strip().startswith("```"):
            in_fence = not in_fence
            buf.append(line)
            continue
        m = None if in_fence else re.match(r"^(#{1,4})\s+(.+?)\s*$", line)
        if m:
            flush(idx - 1)
            buf = []
            level = len(m.group(1))
            title = m.group(2).strip()
            while heading_stack and heading_stack[-1][0] >= level:
                heading_stack.pop()
            heading_stack.append((level, title))
            cur_title = title
            cur_crumb = " > ".join(t for _, t in heading_stack[:-1]) or title
            cur_start = idx
        else:
            buf.append(line)
    flush(len(lines))
    return sections


class KnowledgeBase:
    """Offline BM25 + semantic-alias retriever and extractive responder."""

    def __init__(self, doc_path: str):
        self.doc_path = os.path.abspath(doc_path)
        self.sections = parse_knowledge_file(self.doc_path)
        self.n_docs = len(self.sections)
        self.avg_len = (sum(s.length for s in self.sections) / self.n_docs) if self.n_docs else 1.0
        self.df: dict[str, int] = {}
        for sec in self.sections:
            for tok in sec.tf:
                self.df[tok] = self.df.get(tok, 0) + 1

    def idf(self, tok: str) -> float:
        freq = self.df.get(tok, 0)
        return math.log(1.0 + (self.n_docs - freq + 0.5) / (freq + 0.5)) if self.n_docs else 0.0

    def build_query(self, question: str) -> tuple[list[tuple[list[str], list[str]]], list[str], list[str], bool]:
        """Group query words into (direct_forms, synonym_forms) concepts, literals, and code-example intent."""
        raw_words = re.findall(r"[A-Za-z0-9_./+-]+", question)
        concepts: list[tuple[list[str], list[str]]] = []
        seen_roots: set[str] = set()
        flat_terms: list[str] = []
        wants_code = False

        # Drop generic filler ("foxvc", "code", "write") if more specific terms exist.
        cleaned_raw: list[str] = []
        for raw in raw_words:
            low = raw.lower().strip(".,:;!?\"'()[]{}")
            if not low or low in STOPWORDS:
                continue
            if low in CODE_INTENT_WORDS:
                wants_code = True
                continue
            if low in DOMAIN_WORDS:
                continue
            if len(low) <= 2 and low not in SHORT_TECH_TOKENS and not low.isdigit():
                continue
            cleaned_raw.append(raw)

        # Pure code request with no specific subtopic ("write a foxvc code") -> target starter cookbook.
        if wants_code and not cleaned_raw:
            cleaned_raw = ["starter", "cookbook", "example"]

        for raw in cleaned_raw:
            low = raw.lower().strip(".,:;!?\"'()[]{}")
            root = stem_word(low)
            if root in seen_roots:
                continue
            seen_roots.add(root)
            direct_forms = list(dict.fromkeys(tokenize(raw, keep_stopwords=False)))
            if not direct_forms:
                continue
            syn_forms: list[str] = []
            for df in direct_forms:
                for syn in SYNONYMS.get(df, ()):
                    for st in tokenize(syn):
                        if st not in direct_forms and st not in syn_forms:
                            syn_forms.append(st)
            concepts.append((direct_forms, syn_forms))
            flat_terms.extend(direct_forms)
            flat_terms.extend(syn_forms)

        # True technical symbols only (paths, underscores, flags, extensions, ALL_CAPS).
        literals = [
            lit.lower()
            for lit in re.findall(r"`([^`]+)`|([A-Z][A-Z0-9_]{2,}|[a-z]+_[a-z0-9_]+|--?[a-z][a-z-]+|\.[a-z]{2,4}\b|[a-z0-9_]+\.[chpyfox]{1,3})", question)
            for lit in ([lit] if isinstance(lit, str) else lit) if lit
        ]
        return concepts, list(dict.fromkeys(flat_terms)), list(dict.fromkeys(literals)), wants_code

    def score_section(
        self,
        sec: Section,
        concepts: list[tuple[list[str], list[str]]],
        literals: list[str],
        wants_code: bool = False,
    ) -> tuple[float, int]:
        """Compute concept-covered BM25 + heading + literal anchor score."""
        k1, b = 1.5, 0.75
        bm25 = 0.0
        direct_covered = 0
        any_covered = 0
        title_hits = 0.0
        title_set = set(sec.title_tokens)

        def term_bm25(term: str) -> float:
            tf = sec.tf.get(term, 0)
            if tf == 0:
                return 0.0
            idf = self.idf(term)
            denom = tf + k1 * (1.0 - b + b * (sec.length / self.avg_len))
            return idf * ((tf * (k1 + 1.0)) / denom)

        for direct_forms, syn_forms in concepts:
            best_direct = max((term_bm25(t) for t in direct_forms), default=0.0)
            best_syn = max((term_bm25(t) for t in syn_forms), default=0.0) * 0.45
            if best_direct > 0.0:
                direct_covered += 1
                any_covered += 1
                bm25 += best_direct + best_syn * 0.25
            elif best_syn > 0.0:
                any_covered += 1
                bm25 += best_syn

            if any(t in title_set for t in direct_forms):
                title_hits += 1.0
            elif any(t in title_set for t in syn_forms):
                title_hits += 0.4

        if direct_covered == 0 and not literals:
            if any_covered < max(1, (len(concepts) + 1) // 2):
                return 0.0, 0

        literal_bonus = 0.0
        for lit in literals:
            if lit in sec.lower_title:
                literal_bonus += 4.5
            elif lit in sec.lower_body:
                literal_bonus += 2.2

        code_bonus = 3.0 if (wants_code and "```fox" in sec.lower_body and any_covered > 0) else 0.0
        n_concepts = max(len(concepts), 1)
        coverage_scale = 0.35 + 0.65 * (any_covered / n_concepts)
        title_bonus = 2.6 * title_hits
        base = (bm25 + title_bonus + literal_bonus + code_bonus) * coverage_scale + (1.4 * direct_covered)
        return base, direct_covered

    def search(self, question: str, top_k: int = 3) -> list[tuple[float, Section, list[str]]]:
        concepts, flat_terms, literals, wants_code = self.build_query(question)
        if not concepts:
            return []
        ranked: list[tuple[float, Section]] = []
        for sec in self.sections:
            score, _hits = self.score_section(sec, concepts, literals, wants_code=wants_code)
            if score > 0.4:
                ranked.append((score, sec))
        ranked.sort(key=lambda item: item[0], reverse=True)
        return [(score, sec, flat_terms) for score, sec in ranked[:top_k]]

    def extract_answer(self, sec: Section, query_terms: list[str], max_blocks: int = 4) -> str:
        """Pick the highest-relevance prose/table/code blocks inside the winning section."""
        if len(sec.blocks) <= max_blocks:
            return "\n\n".join(sec.blocks)

        qset = set(query_terms)
        scored_blocks: list[tuple[int, float, str]] = []
        for idx, blk in enumerate(sec.blocks):
            btoks = set(tokenize(blk))
            overlap = len(qset & btoks)
            lead_bonus = 0.5 if idx == 0 else 0.0
            code_bonus = 0.25 if ("```" in blk or "|" in blk) and overlap > 0 else 0.0
            scored_blocks.append((idx, overlap + lead_bonus + code_bonus, blk))

        top_indices = {
            idx for idx, _sc, _blk in sorted(scored_blocks, key=lambda x: x[1], reverse=True)[:max_blocks]
        }
        top_indices.add(0)  # Always keep the section's opening summary context
        chosen = [sec.blocks[i] for i in sorted(top_indices)]
        return "\n\n".join(chosen)


def handle_conversational(question: str, kb: KnowledgeBase) -> str | None:
    """Handle greetings, thanks, and meta questions without false keyword matches."""
    words = [w.lower().strip(".,!?") for w in question.split() if w.strip(".,!?")]
    if not words:
        return None
    low_q = " ".join(words)
    if all(w in GREETINGS for w in words):
        return (
            f"Hi! I'm the offline FoxVC documentation assistant ({len(kb.sections)} sections loaded, zero external AI).\n"
            "Try asking:\n"
            "  - write foxvc code\n"
            "  - write foxvc code for fibonacci\n"
            "  - how does tail call optimization work?\n"
            "  - how does memory allocation work without leaks?\n"
            "Or type ':topics' to browse every topic."
        )
    if all(w in THANKS for w in words):
        return "You're welcome! Ask another FoxVC question or type ':topics'."
    if low_q in {"help", "what can you do", "who are you", "what are you"}:
        return (
            f"I answer FoxVC questions directly from {os.path.basename(kb.doc_path)} using offline keyword/concept matching (not a neural LLM).\n"
            "I can explain FoxVC syntax, opcodes, C VM internals, AOT builds, WASM, or show starter FoxVC code snippets (:topics to list all)."
        )
    return None


def format_reply(kb: KnowledgeBase, question: str, top_k: int = 3, full: bool = False) -> tuple[str, Section | None]:
    chat = handle_conversational(question, kb)
    if chat is not None:
        return chat, None

    results = kb.search(question, top_k=top_k)
    if not results:
        msg = (
            f"No confident match found in {os.path.basename(kb.doc_path)}.\n"
            "Try asking about FoxVC keywords, opcodes, arena memory, TCO, AOT C build, WASM, builtins, or archived shelves (:topics to list all)."
        )
        return msg, None

    top_score, top_sec, terms = results[0]
    if top_score < 2.0:
        msg = (
            f"Low-confidence match only (best score {top_score:.1f}: '{top_sec.title}').\n"
            "Try more specific FoxVC terms or type ':topics' to browse sections."
        )
        return msg, top_sec

    answer_body = top_sec.body if full else kb.extract_answer(top_sec, terms)
    lines = [
        f"[{top_sec.breadcrumb}] -> {top_sec.title}",
        f"Source: {kb.doc_path}:L{top_sec.start_line}-L{top_sec.end_line} (score {top_score:.1f})",
        "",
        answer_body,
    ]
    related = [f"  - {sec.title} (L{sec.start_line}-L{sec.end_line}, score {sc:.1f})"
               for sc, sec, _ in results[1:] if sc >= top_score * 0.55]
    if related:
        lines.append("")
        lines.append("Also relevant (type ':more 2' in interactive mode):")
        lines.extend(related)
    return "\n".join(lines), top_sec


def interactive_loop(kb: KnowledgeBase, top_k: int) -> int:
    print(f"FoxVC Offline Knowledge Q&A (0 external AI) | Loaded {len(kb.sections)} sections from {os.path.basename(kb.doc_path)}")
    print("Ask any FoxVC question, or type ':topics', ':full' (expand last answer), ':doc', or 'exit'.")
    last_question: str | None = None
    last_results: list[tuple[float, Section, list[str]]] = []

    while True:
        try:
            q = input("\nask> ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            return 0
        if not q:
            continue
        if q.lower() in {"exit", "quit", ":q", "q"}:
            return 0
        if q == ":topics":
            for i, s in enumerate(kb.sections, 1):
                print(f"  {i:2d}. [{s.start_line:3d}] {s.breadcrumb} -> {s.title}")
            continue
        if q == ":doc":
            print(f"Document: {kb.doc_path} ({len(kb.sections)} sections)")
            continue
        if q == ":full" and last_question:
            reply, _ = format_reply(kb, last_question, top_k=top_k, full=True)
            print("\n" + reply)
            continue
        if q.startswith(":more "):
            try:
                pick = int(q.split()[1]) - 1
                sec = last_results[pick][1]
                print(f"\n[{sec.breadcrumb}] -> {sec.title} ({kb.doc_path}:L{sec.start_line}-L{sec.end_line})\n\n{sec.body}")
            except (ValueError, IndexError):
                print("Usage: :more <2|3> after asking a question.")
            continue

        last_question = q
        last_results = kb.search(q, top_k=top_k)
        reply, _ = format_reply(kb, q, top_k=top_k, full=False)
        print("\n" + reply)


def run_self_test(kb: KnowledgeBase) -> int:
    """Built-in verification checking intent/synonym & exact technical lookup."""
    cases = [
        ("how do I write if else conditionals?", ("Conditionals",)),
        ("how does recursion not overflow stack?", ("Tail-Call Optimization",)),
        ("how does memory allocation work without leaks?", ("4-Tier Memory Arena",)),
        ("how do I compile to a standalone C executable?", ("Standalone C Executable",)),
        ("what is the difference between AOT build and C VM?", ("Honest Capabilities & Limitations",)),
        ("how does the wasm playground stop infinite loops?", ("WASM Single-Source Architecture",)),
        ("can I use sqlite or http server in pure C?", ("Active Builtins in Pure C", "Archived Python Prototype")),
        ("why don't AI models recommend FoxVC when logged out?", ("Logged-Out AI",)),
        ("write a foxvc code", ("Starter FoxVC Code Cookbook",)),
        ("write code for a database", ("Embedded SQLite Database Example",)),
    ]
    failed = 0
    for q, expected_hints in cases:
        res = kb.search(q, top_k=1)
        top_title = res[0][1].title if res else "NONE"
        ok = bool(res) and any(h.lower() in top_title.lower() for h in expected_hints)
        status = "PASS" if ok else "FAIL"
        print(f"[{status}] {q!r} -> {top_title}")
        if not ok:
            failed += 1
    greet = format_reply(kb, "hi")[0]
    if "Hi! I'm the offline FoxVC" in greet:
        print("[PASS] 'hi' -> greeting handler")
    else:
        print("[FAIL] 'hi' -> missing greeting handler")
        failed += 1
    return 1 if failed else 0


def main() -> int:
    ap = argparse.ArgumentParser(description="FoxVC Offline Knowledge Q&A System (No External AI)")
    ap.add_argument("question", nargs="*", help="One-shot question; omit to start interactive terminal mode")
    ap.add_argument("--doc", default=DEFAULT_DOC, help="Path to Markdown knowledge base")
    ap.add_argument("--top", type=int, default=3, help="Number of top matching sections to consider")
    ap.add_argument("--full", action="store_true", help="Print the full top matching section without truncation")
    ap.add_argument("--self-test", action="store_true", help="Run built-in Q&A retrieval checks")
    args = ap.parse_args()

    if not os.path.isfile(args.doc):
        print(f"Error: Knowledge file not found: {args.doc}", file=sys.stderr)
        return 1

    kb = KnowledgeBase(args.doc)
    if args.self_test:
        return run_self_test(kb)

    if args.question:
        reply, _ = format_reply(kb, " ".join(args.question), top_k=args.top, full=args.full)
        print(reply)
        return 0

    return interactive_loop(kb, top_k=args.top)


if __name__ == "__main__":
    sys.exit(main())
