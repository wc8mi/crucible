#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""A lint for Simplified Technical English (ASD-STE100) in Markdown: the form checks a program can make.

The rules and the word lists are in site/crucible/docs/ste.toml. The lint checks sentence length (numbered steps are
procedures, the rest descriptive), paragraph length, passive voice, -ing verb forms, contractions, words STE does not
approve, phrasal verbs and terms with one approved name. It cannot judge meaning: an approved word in a sense STE
does not approve, an unclear sentence or a word missing from the lists passes. Text in `code` and **bold** is a
technical name (a key, menu or field): the word checks skip it, the length checks count it.

    tools/ste_lint.py FILE.md ...       # one problem a line; exit 1 if any
"""

import re
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RULES = ROOT / 'site' / 'crucible' / 'docs' / 'ste.toml'

# a sentence ends at . ! or ? and a space, before a capital, a digit, a quote, a bracket or a mark
SENTENCE_END = re.compile(r'(?<=[.!?])["\')\]]?\s+(?=[A-Z0-9"\'(`*\[])')
WORD = re.compile(r"[A-Za-z0-9][A-Za-z0-9'’./+-]*")
CONTRACTION = re.compile(r"\b\w+(?:n['’]t|['’](?:re|ll|ve|d|m))\b", re.I)


def load_rules(path=RULES):
    return tomllib.loads(Path(path).read_text())


def _phrase(words):
    """One pattern for a list of lowercase words and phrases, whole words only."""
    alts = sorted(words, key=len, reverse=True)
    return re.compile(r'(?<![\w-])(' + '|'.join(re.escape(w).replace(r'\ ', r'\s+') for w in alts) + r')(?![\w-])',
                      re.I) if alts else None


class Lint:
    def __init__(self, rules, extra=None):
        """extra: {word or phrase: why} that fail as well (the audit's names of switched-off features)."""
        self.rules = rules
        p = rules['passive']
        self.passive = re.compile(r'\b(' + '|'.join(p['be']) + r")\s+(?:not\s+)?(?:\w+ly\s+)?(\w+ed|"
                                  + '|'.join(p['irregular']) + r')\b', re.I)
        self.adjectives = set(p.get('adjectives', ()))
        self.ing_allow = set(rules['ing']['allow'])
        self.lists = []
        for key, label in (('words', 'word'), ('phrasal', 'phrasal verb'), ('terms', 'term')):
            table = {k.lower(): v for k, v in rules.get(key, {}).items()}
            if table:
                self.lists.append((label, table, _phrase(table)))
        if extra:
            table = {k.lower(): v for k, v in extra.items()}
            self.lists.append(('off', table, _phrase(table)))

    def words(self, text):
        """Problems with the words of plain text (technical names already taken out)."""
        out = []
        for m in self.passive.finditer(text):
            if m.group(2).lower() not in self.adjectives:
                out.append(('passive', f'"{m.group(0)}": use the active voice'))
        for m in re.finditer(r"\b[A-Za-z]+ings?\b", text):
            w = m.group(0).lower()
            if w not in self.ing_allow and w.rstrip('s') not in self.ing_allow and len(w.rstrip('s')) > 4:
                out.append(('ing', f'"{m.group(0)}": no -ing verb forms'))
        for m in CONTRACTION.finditer(text):
            out.append(('contraction', f'"{m.group(0)}": write the words in full'))
        for label, table, pattern in self.lists:
            for m in pattern.finditer(text):
                key = re.sub(r'\s+', ' ', m.group(1).lower())
                if label == 'off':
                    out.append(('off', f'"{m.group(1)}": {table[key]}'))
                else:
                    out.append((label, f'"{m.group(1)}": use {table[key]}'))
        return out

    def sentences(self, full, kind):
        """Problems with the sentences of one block of text: (count of sentences, problems)."""
        limit = self.rules['length'][kind]
        parts = [s for s in SENTENCE_END.split(full.strip()) if WORD.search(s)]
        out = []
        for s in parts:
            n = len(WORD.findall(s))
            if n > limit:
                out.append(('length', f'{n} words in a {kind} sentence (at most {limit}): "{s[:60]}..."'))
        return len(parts), out


def _inline_text(token):
    """(full text, word text) of an inline token: code and bold count for length only."""
    full, words, strong = [], [], 0
    for c in token.children or ():
        if c.type == 'strong_open':
            strong += 1
        elif c.type == 'strong_close':
            strong -= 1
        elif c.type in ('text', 'code_inline'):
            full.append(c.content)
            words.append(' ' if c.type == 'code_inline' or strong else c.content)
        elif c.type in ('softbreak', 'hardbreak'):
            full.append(' ')
            words.append(' ')
    return ''.join(full), ''.join(words)


def lint(markdown, rules=None, extra=None, start_line=1):
    """[(line, rule, message)] for a Markdown text (no front matter; comments are skipped)."""
    from markdown_it import MarkdownIt		# site/requirements.txt
    rules = rules or load_rules()
    checker = Lint(rules, extra)
    md = MarkdownIt('commonmark').enable('table')
    tokens = md.parse(re.sub(r'<!--.*?-->', lambda m: '\n' * m.group(0).count('\n'), markdown, flags=re.S))
    lists, out, block = [], [], None
    for i, t in enumerate(tokens):
        if t.type == 'ordered_list_open':
            lists.append('procedure')
        elif t.type == 'bullet_list_open':
            lists.append('descriptive')
        elif t.type in ('ordered_list_close', 'bullet_list_close'):
            lists.pop()
        elif t.type in ('paragraph_open', 'heading_open', 'th_open', 'td_open'):
            block = t.type
        elif t.type == 'inline':
            line = (t.map[0] if t.map else (tokens[i - 1].map or [0])[0]) + start_line
            full, words = _inline_text(t)
            words = re.sub(r'\{\{[^}]*\}\}', ' ', words)
            for rule, msg in checker.words(words):
                out.append((line, rule, msg))
            if block in ('paragraph_open', 'th_open', 'td_open'):
                kind = lists[-1] if lists and block == 'paragraph_open' else 'descriptive'
                count, problems = checker.sentences(full, kind)
                out += [(line, rule, msg) for rule, msg in problems]
                if block == 'paragraph_open' and count > rules['length']['paragraph']:
                    out.append((line, 'paragraph', f'{count} sentences in a paragraph (at most '
                                f'{rules["length"]["paragraph"]})'))
    return out


def self_test():
    def bad(text, rule, **kw):
        got = [r for _, r, _ in lint(text, **kw)]
        assert rule in got, (text, rule, got)

    def good(text, **kw):
        got = lint(text, **kw)
        assert not got, (text, got)
    good('Push **PTT** to talk. The radio sends your voice.\n')
    good('1. Push and hold **Scanning key**.\n2. Release the key.\n')		# bold: a technical name
    bad('The channel is selected by the radio and then the list is shown.\n', 'passive')
    good('The radio is connected.\n')
    bad('Scanning stops when a signal comes.\n', 'ing')
    good('Open **Settings** and find the setting.\n')
    bad('You can utilize the menu.\n', 'word')
    bad('Turn on the radio.\n', 'phrasal verb')
    bad('The radio does not need a codeplug.\n', 'word')
    bad("The radio doesn't stop.\n", 'contraction')
    bad('1. ' + ' '.join(['word'] * 21) + '.\n', 'length')
    good('- ' + ' '.join(['word'] * 21) + '.\n')
    bad(' '.join(['word'] * 26) + '.\n', 'length')
    bad(' '.join(['One sentence.'] * 7) + '\n', 'paragraph')
    good('| Key | What |\n|---|---|\n| **OK** | Opens the menu. |\n')
    bad('Use the hotspot.\n', 'off', extra={'hotspot': 'off in Crucible'})
    good('Use `CONFIG_SCANNING=y` here.\n')
    good('<!-- spec: docs/spec/scanning.md -->\nThe radio stops.\n')
    assert lint('Line one.\n\nScanning here.\n')[0][0] == 3
    print('ste_lint: self-test passed')


def main(argv):
    if argv[1:] == ['--self-test']:
        self_test()
        return 0
    problems = 0
    rules = load_rules()
    for name in argv[1:]:
        for line, rule, msg in lint(Path(name).read_text(), rules):
            print(f'{name}:{line}: {rule}: {msg}')
            problems += 1
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
