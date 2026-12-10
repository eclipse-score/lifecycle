# *******************************************************************************
# Copyright (c) 2026 Contributors to the Eclipse Foundation
#
# See the NOTICE file(s) distributed with this work for additional
# information regarding copyright ownership.
#
# This program and the accompanying materials are made available under the
# terms of the Apache License Version 2.0 which is available at
# https://www.apache.org/licenses/LICENSE-2.0
#
# SPDX-License-Identifier: Apache-2.0
# *******************************************************************************

"""Sphinx extension providing the ``requirements-statistics`` directive.

It renders the statistics of the valid lifecycle requirements: how many are
implemented, per language, and how many are verified by tests. The data comes
from the traceability links that docs-as-code collects:

- ``source_code_link``: the ``req-Id:`` tags in the source code. The file
  extension decides the language (see ``Language``).
- ``fully_verifies_back`` / ``partially_verifies_back``: the ``testcase``
  needs created from the ``test.xml`` reports, with their ``result``.

As for ``feat-req-verification-table``, the directive emits a placeholder that
is rendered once all needs and their backlinks are resolved. Its argument
names the view to render:

``traceability-table``
    One row per requirement with the number of links of each kind: C++ code,
    Rust code, C++ tests, Rust tests, integration tests, other tests (see ``COLUMNS``).
    A toolbar above it searches, filters and hides columns (``_TABLE_SCRIPT``).
``overview``
    Headline tiles.
``implementation-chart``
    One meter per component and language: the share of implemented requirements.
``implementation-table``
    The requirements and their code links in the language given by ``:language:``.
``verification-chart``
    One stacked bar per requirement scope: fully, partially, not verified.
``verification-table``
    The requirements of the scope given by ``:scope:`` and their tests.
``test-results-chart``
    The results of all tests that verify a requirement.
``test-table``
    The tests with the result given by ``:result:``.

The charts are plain HTML and CSS: they follow the light and dark theme of the
page, and hovering or focusing a segment shows its count.
"""

import html
import re
from dataclasses import dataclass
from enum import Enum
from functools import cached_property

from docutils import nodes
from docutils.parsers.rst import directives
from feat_req_verification_table import VerificationState, requirement_state
from sphinx.util.docutils import SphinxDirective
from sphinx_needs.data import SphinxNeedsData
from sphinx_needs.utils import row_col_maker

_VALID_STATUSES = ("valid", "valid_inspected")


@dataclass(frozen=True)
class Scope:
    """A group of requirements: a need type, satisfied by one need."""

    key: str
    title: str
    need_type: str
    satisfied_by: str

    def contains(self, need):
        """Return whether ``need`` belongs to this scope."""
        return need["type"] == self.need_type and self.satisfied_by in need.get(
            "satisfied_by", []
        )


FEATURE = Scope("feature", "Feature requirements", "feat_req", "feat__lifecycle")
HEALTH_MONITOR = Scope(
    "health_monitor", "Health Monitor", "comp_req", "comp__health_monitor"
)
LAUNCH_MANAGER = Scope(
    "launch_manager", "Launch Manager", "comp_req", "comp__lifecycle_launch_manager"
)
SCOPES = {scope.key: scope for scope in (FEATURE, HEALTH_MONITOR, LAUNCH_MANAGER)}


class Language(Enum):
    """An implementation language and the file extensions of its sources."""

    CPP = ("C++", (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"))
    RUST = ("Rust", (".rs",))

    def __init__(self, label, suffixes):
        self.label = label
        self.suffixes = suffixes

    @classmethod
    def of_file(cls, path):
        """Return the language of the file ``path``, or None for another file."""
        return next(
            (language for language in cls if path.endswith(language.suffixes)), None
        )


# The components implemented in a language. A requirement of another component
# is listed for the language only if it has a code link in that language.
IMPLEMENTATIONS = {
    Language.CPP: (HEALTH_MONITOR, LAUNCH_MANAGER),
    Language.RUST: (HEALTH_MONITOR,),
}

# A pytest test names the Health Monitor implementation it runs against in
# its parameters, e.g. ``test_heartbeat_outside_range[rust-missing]``.
_TEST_PARAMETERS = re.compile(r"\[([^\]]*)\]$")
_LANGUAGE_PARAMETERS = {"cpp": Language.CPP, "rust": Language.RUST}


class TestResult(Enum):
    """The result of a test, its label and status tone (see the CSS classes ``lc-good`` etc.).

    The definition order is the order in charts and legends.
    """

    PASSED = ("passed", "good")
    FAILED = ("failed", "critical")
    SKIPPED = ("skipped or disabled", "neutral")

    def __init__(self, label, tone):
        self.label = label
        self.tone = tone

    @classmethod
    def of(cls, test):
        """Return the result of a ``testcase`` need, counting ``disabled`` as skipped."""
        result = test.get("result", "")
        if result == "passed":
            return cls.PASSED
        if result == "failed":
            return cls.FAILED
        return cls.SKIPPED


_STATE_TONES = {
    VerificationState.VERIFIED: "good",
    VerificationState.PARTLY_VERIFIED: "warning",
    VerificationState.NOT_VERIFIED: "critical",
}


def _tone(state):
    """Return the status tone of a ``VerificationState`` or ``TestResult``."""
    return state.tone if isinstance(state, TestResult) else _STATE_TONES[state]


@dataclass(frozen=True)
class CodeLink:
    """A ``req-Id:`` tag in the source code."""

    path: str
    line: str
    url: str

    @classmethod
    def parse(cls, entry):
        """Parse a ``source_code_link`` entry: ``url<>path:line`` or ``path:line``."""
        url, _, location = entry.rpartition("<>")
        path, _, line = location.rpartition(":")
        return cls(path, line, url) if path else cls(location, "", url)

    @property
    def language(self):
        """The language of the linked file, or None."""
        return Language.of_file(self.path)


def code_links(need):
    """Return the code links of ``need``."""
    raw = need.get("source_code_link") or ""
    entries = raw if isinstance(raw, list) else raw.split(",")
    return [CodeLink.parse(entry.strip()) for entry in entries if entry.strip()]


def test_languages(test):
    """Return the languages of the implementations a ``testcase`` need exercises.

    A C++ or Rust test file tells it directly, a pytest test by a ``cpp`` or
    ``rust`` parameter. An integration test without such a parameter runs the
    C++ implementations only: the Launch Manager has no other, and a Health
    Monitor test against Rust carries the ``rust`` parameter. Other tests, e.g.
    the Python tests of scripts, return none.
    """
    language = Language.of_file(test.get("file") or "")
    if language:
        return [language]
    match = _TEST_PARAMETERS.search(test.get("name") or "")
    parameters = set(re.split(r"[-,\s]+", match.group(1))) if match else set()
    languages = [
        language for key, language in _LANGUAGE_PARAMETERS.items() if key in parameters
    ]
    if languages or TestKind.of(test) is not TestKind.INTEGRATION:
        return languages
    return [Language.CPP]


class TestKind(Enum):
    """The kind of a test, told by its file. The definition order is the column order."""

    CPP = "C++ tests"
    RUST = "Rust tests"
    INTEGRATION = "Integration tests"
    OTHER = "Other tests"

    @classmethod
    def of(cls, test):
        """Return the kind of a ``testcase`` need.

        Tests in ``tests/integration`` are integration tests, whatever their
        language. Other tests are C++ or Rust tests by their file, e.g. the
        GoogleTest unit tests. The rest, e.g. Python tests of scripts, are other tests.
        """
        path = test.get("file") or ""
        if path.startswith("tests/integration/"):
            return cls.INTEGRATION
        language = Language.of_file(path)
        return {Language.CPP: cls.CPP, Language.RUST: cls.RUST}.get(language, cls.OTHER)


@dataclass
class Requirement:
    """A valid requirement in one of the ``SCOPES``, with its links."""

    need: object
    scope: Scope
    code_links: list
    tests: list

    @property
    def state(self):
        """The verification state, as in the module verification report."""
        return requirement_state(self.need)

    def links_in(self, language):
        """Return the code links in files of ``language``."""
        return [link for link in self.code_links if link.language is language]

    def code_applies(self, language):
        """Return whether the requirement is expected to be implemented in ``language``.

        That is the case for the components implemented in it (see
        ``IMPLEMENTATIONS``) and wherever a code link in it exists.
        """
        return self.scope in IMPLEMENTATIONS[language] or bool(self.links_in(language))

    def tests_of(self, kind):
        """Return the linked tests of ``kind``."""
        return [test for test in self.tests if TestKind.of(test) is kind]

    @property
    def results(self):
        """Return the number of linked tests per result."""
        return _count(TestResult.of(test) for test in self.tests)


class Statistics:
    """The requirements of all scopes, collected from the resolved needs."""

    def __init__(self, needs):
        self._needs = needs
        self.requirements = [
            self._requirement(need, scope)
            for scope in SCOPES.values()
            for need in needs.values()
            if scope.contains(need) and need.get("status") in _VALID_STATUSES
        ]

    def _requirement(self, need, scope):
        """Collect the code links and the verifying tests of ``need``."""
        test_ids = dict.fromkeys(
            [
                *need.get("fully_verifies_back", []),
                *need.get("partially_verifies_back", []),
            ]
        )
        tests = [
            self._needs[test_id]
            for test_id in test_ids
            if test_id in self._needs and self._needs[test_id]["type"] == "testcase"
        ]
        return Requirement(need, scope, code_links(need), tests)

    def in_scope(self, scope):
        """Return the requirements of ``scope``."""
        return [
            requirement
            for requirement in self.requirements
            if requirement.scope is scope
        ]

    def implementation(self, language, scope=None):
        """Return the requirements listed for ``language``, see ``IMPLEMENTATIONS``.

        With ``scope``, only those of that scope.
        """
        return [
            requirement
            for requirement in self.requirements
            if requirement.code_applies(language) and scope in (None, requirement.scope)
        ]

    @cached_property
    def tests(self):
        """The tests that verify at least one requirement, each once."""
        tests = {}
        for requirement in self.requirements:
            for test in requirement.tests:
                tests.setdefault(test["id"], test)
        return list(tests.values())


@dataclass(frozen=True)
class Column:
    """A column of the traceability table: code links in a language, or tests of a kind."""

    title: str
    language: Language | None = None
    kind: TestKind | None = None

    @property
    def key(self):
        """Return the identifier used in CSS classes, e.g. ``cpp-code``."""
        if self.language:
            return f"{self.language.name.lower()}-code"
        return f"{self.kind.name.lower()}-tests"

    def applies(self, requirement):
        """Return whether the column applies. Code applies only in the expected languages."""
        return self.kind is not None or requirement.code_applies(self.language)

    def links(self, requirement):
        """Return the code links or the tests of ``requirement`` in this column."""
        if self.language:
            return requirement.links_in(self.language)
        return requirement.tests_of(self.kind)


COLUMNS = (
    Column("C++ code", language=Language.CPP),
    Column("Rust code", language=Language.RUST),
    *(Column(kind.value, kind=kind) for kind in TestKind),
)


def _count(states):
    """Return a dict with the number of occurrences of every state."""
    counts = {}
    for state in states:
        counts[state] = counts.get(state, 0) + 1
    return counts


def _percent(part, whole):
    """Return ``part`` as a rounded percentage of ``whole``."""
    return round(100 * part / whole) if whole else 0


def _implemented(requirements, language):
    """Return how many of ``requirements`` have a code link in ``language``."""
    return sum(1 for requirement in requirements if requirement.links_in(language))


def _covered(requirements):
    """Return how many of ``requirements`` are fully or partially verified."""
    return sum(1 for r in requirements if r.state is not VerificationState.NOT_VERIFIED)


# --- HTML charts ------------------------------------------------------------


def _raw(markup):
    """Wrap HTML markup into a node, which other builders ignore."""
    return nodes.raw("", markup, format="html")


def _e(text):
    """Escape text for HTML content and attribute values."""
    return html.escape(str(text), quote=True)


def _segments(counts, order, total, css_class):
    """Render one segment per non-empty state, its width proportional to its count."""
    markup = []
    for state in order:
        count = counts.get(state, 0)
        if not count:
            continue
        tip = f"{state.label.capitalize()}: {count} ({_percent(count, total)}%)"
        label = f'<span class="lc-block-label">{_percent(count, total)}%</span>'
        markup.append(
            f'<span class="{css_class} lc-{_tone(state)}" style="flex-grow: {count}" '
            f'tabindex="0" role="img" aria-label="{_e(tip)}" data-tip="{_e(tip)}">'
            f"{label if css_class == 'lc-block' and count / total >= 0.12 else ''}</span>"
        )
    return "".join(markup)


def _legend(entries):
    """Render a legend: ``entries`` are ``(tone, text)`` pairs."""
    keys = "".join(
        f'<span class="lc-key lc-{tone}">{_e(text)}</span>' for tone, text in entries
    )
    return f'<div class="lc-legend">{keys}</div>'


def _meter(part, whole, label):
    """Render a meter showing ``part`` of ``whole``."""
    return (
        f'<span class="lc-meter" role="img" aria-label="{_e(label)}" data-tip="{_e(label)}" '
        f'tabindex="0"><span style="width: {100 * part / whole if whole else 0:.2f}%"></span></span>'
    )


def _tile(label, value, note, figure=""):
    """Render a headline tile."""
    return (
        f'<div class="lc-tile"><div class="lc-tile-label">{_e(label)}</div>'
        f'<div class="lc-tile-value">{_e(value)}</div>{figure}'
        f'<div class="lc-tile-note">{note}</div></div>'
    )


def _overview(stats):
    """Render the headline tiles."""
    tiles = []
    for language in Language:
        requirements = stats.implementation(language)
        done = _implemented(requirements, language)
        tiles.append(
            _tile(
                f"Implemented in {language.label}",
                f"{_percent(done, len(requirements))}%",
                f"{done} of {len(requirements)} requirements have a code link",
                _meter(
                    done,
                    len(requirements),
                    f"{done} of {len(requirements)} implemented",
                ),
            )
        )
    requirements = stats.requirements
    counts = _count(requirement.state for requirement in requirements)
    covered = _covered(requirements)
    tiles.append(
        _tile(
            "Covered by tests",
            f"{_percent(covered, len(requirements))}%",
            f"{covered} of {len(requirements)} requirements are fully or partially verified",
            f'<div class="lc-stack lc-stack-thin">'
            f"{_segments(counts, VerificationState, len(requirements), 'lc-seg')}</div>",
        )
    )
    failed = sum(1 for test in stats.tests if TestResult.of(test) is TestResult.FAILED)
    badge = (
        '<span class="lc-badge lc-critical">failing</span>'
        if failed
        else '<span class="lc-badge lc-good">passing</span>'
    )
    tiles.append(
        _tile(
            "Failed tests",
            str(failed),
            f"of {len(stats.tests)} tests linked to requirements",
            badge,
        )
    )
    return f'<div class="lc-stats lc-tiles">{"".join(tiles)}</div>'


def _row(name, note, bar, figure):
    """Render one row of a chart: name and note, bar, figure."""
    return (
        f'<div class="lc-row-name">{name}<span class="lc-row-note">{_e(note)}</span></div>'
        f'<div class="lc-row-bar">{bar}</div><div class="lc-row-figure">{_e(figure)}</div>'
    )


def _implementation_chart(stats):
    """Render one meter per component and language."""
    rows = []
    for scope in SCOPES.values():
        for language in (
            language for language in Language if scope in IMPLEMENTATIONS[language]
        ):
            requirements = stats.implementation(language, scope)
            done = _implemented(requirements, language)
            label = f"{scope.title}, {language.label}: {done} of {len(requirements)} implemented"
            rows.append(
                _row(
                    f'{_e(scope.title)} <span class="lc-chip">{_e(language.label)}</span>',
                    f"{done} of {len(requirements)} requirements",
                    _meter(done, len(requirements), label),
                    f"{_percent(done, len(requirements))}%",
                )
            )
    return (
        f'<div class="lc-stats">{_legend([("accent", "with a code link")])}'
        f'<div class="lc-rows">{"".join(rows)}</div></div>'
    )


def _verification_chart(stats):
    """Render one stacked bar per scope: fully, partially, not verified."""
    rows = []
    for scope in SCOPES.values():
        requirements = stats.in_scope(scope)
        counts = _count(requirement.state for requirement in requirements)
        rows.append(
            _row(
                _e(scope.title),
                f"{len(requirements)} requirements",
                f'<div class="lc-stack" role="group" aria-label="{_e(scope.title)}">'
                f"{_segments(counts, VerificationState, len(requirements), 'lc-seg')}</div>",
                f"{_percent(_covered(requirements), len(requirements))}%",
            )
        )
    legend = _legend((_tone(state), state.label) for state in VerificationState)
    head = '<div></div><div></div><div class="lc-row-figure lc-col-head">covered</div>'
    return f'<div class="lc-stats">{legend}<div class="lc-rows">{head}{"".join(rows)}</div></div>'


def _test_results_chart(stats):
    """Render the results of the linked tests as one segmented bar."""
    counts = _count(TestResult.of(test) for test in stats.tests)
    total = len(stats.tests)
    legend = _legend(
        (result.tone, f"{result.label.capitalize()} {counts.get(result, 0)}")
        for result in TestResult
    )
    bar = _segments(counts, TestResult, total, "lc-block")
    return (
        f'<div class="lc-stats"><div class="lc-segbar" role="group" '
        f'aria-label="Results of {total} tests">{bar}</div>{legend}</div>'
    )


# --- Tables -----------------------------------------------------------------


def _badge(tone, text):
    """Return a status badge: an icon in the tone's colour and the text."""
    return nodes.inline("", text, classes=["lc-badge", f"lc-{tone}"])


def _chip(text):
    """Return a neutral label, e.g. for a language."""
    return nodes.inline("", text, classes=["lc-chip"])


def _entry(*children):
    """Return a table cell holding ``children`` in one paragraph."""
    return nodes.entry("", nodes.paragraph("", "", *children))


def _joined(items, separator=", "):
    """Return ``items`` (nodes) with ``separator`` text in between."""
    joined = []
    for index, item in enumerate(items):
        if index:
            joined.append(nodes.Text(separator))
        joined.append(item)
    return joined


def _table(headers, rows, css_class):
    """Return a docutils table, or a note in place of an empty one."""
    if not rows:
        return nodes.paragraph("", "", _badge("good", "None."), classes=["lc-empty"])
    tgroup = nodes.tgroup(cols=len(headers))
    # The HTML writer needs one colspec per column. The browser sets the widths.
    tgroup += [nodes.colspec() for _ in headers]
    header = nodes.row()
    for title in headers:
        header += nodes.entry("", nodes.paragraph(text=title))
    tgroup += nodes.thead("", header)
    tgroup += nodes.tbody("", *rows)
    return nodes.table("", tgroup, classes=["lc-table", css_class])


def _code_link(link):
    """Return a code link as ``file:line``, linked to its source if possible."""
    text = f"{link.path.rsplit('/', 1)[-1]}:{link.line}" if link.line else link.path
    if link.url:
        return nodes.reference("", text, refuri=link.url, reftitle=link.path)
    return nodes.literal("", text)


def _results_text(counts):
    """Return e.g. ``12 passed · 1 failed`` for the results of a requirement's tests."""
    parts = [
        f"{counts[result]} {result.name.lower()}"
        for result in TestResult
        if counts.get(result)
    ]
    return nodes.Text(" · ".join(parts) if parts else "no tests")


def _muted(text):
    """Return text in the muted ink, e.g. ``n/a``."""
    return nodes.inline("", text, classes=["lc-muted"])


def _link_cell(column, requirement):
    """Return the nodes of a traceability table cell.

    Code: the number of code links, or a missing link where the language is
    expected. Tests: the number of linked tests, in the tone of their results,
    and for integration tests the implementations they exercise.
    """
    if not column.applies(requirement):
        return [_muted("n/a")]
    links = column.links(requirement)
    if column.language:
        return [_badge("good", str(len(links))) if links else _badge("critical", "0")]
    if not links:
        return [_muted("–")]
    results = _count(TestResult.of(test) for test in links)
    if results.get(TestResult.FAILED):
        badge = _badge("critical", f"{len(links)}, {results[TestResult.FAILED]} failed")
    else:
        tone = "good" if results.get(TestResult.PASSED) else "neutral"
        badge = _badge(tone, str(len(links)))
    if column.kind is not TestKind.INTEGRATION:
        return [badge]
    languages = {language for test in links for language in test_languages(test)}
    return [
        badge,
        *(_chip(language.label) for language in Language if language in languages),
    ]


def _slug(state):
    """Return the CSS name of a verification state, e.g. ``partly-verified``."""
    return state.name.lower().replace("_", "-")


def _row_classes(scope, requirement):
    """Return the classes the toolbar filters a traceability table row by.

    A column that does not apply to the requirement ("n/a") gets neither
    ``lc-has-*`` nor ``lc-lacks-*``.
    """
    classes = [f"lc-scope-{scope.key}", f"lc-state-{_slug(requirement.state)}"]
    for column in COLUMNS:
        if column.applies(requirement):
            presence = "has" if column.links(requirement) else "lacks"
            classes.append(f"lc-{presence}-{column.key}")
    return classes


def _options(options):
    """Return ``<option>`` elements, with a group for each ``(label, [options])`` item."""
    return "".join(
        f'<optgroup label="{_e(value)}">{_options(text)}</optgroup>'
        if isinstance(text, list)
        else f'<option value="{_e(value)}">{_e(text)}</option>'
        for value, text in options
    )


def _select(label, prefix, options):
    """Return a filter drop-down, matching rows with the class ``prefix + value``."""
    items = _options(options)
    return (
        f'<select class="lc-filter" data-prefix="{_e(prefix)}" '
        f'aria-label="{_e(label)}">{items}</select>'
    )


_PAGE_SIZES = (10, 25, 50, 100)
_DEFAULT_PAGE_SIZE = 25


def _toolbar(headers):
    """Return the search, filter, column and page size controls of the table.

    The toolbar stays hidden until its script runs, so it never shows without
    working.
    """
    scopes = [(scope.key, scope.title) for scope in SCOPES.values()]
    states = [(_slug(state), state.label) for state in VerificationState]
    links = [("", "Any links")]
    for presence, label in (("has", "With"), ("lacks", "Without")):
        group = [(f"{presence}-{c.key}", f"{label} {c.title}") for c in COLUMNS]
        links.append((label, group))
    columns = "".join(
        f'<label><input type="checkbox" data-column="{index}" checked> {_e(title)}'
        "</label>"
        for index, title in enumerate(headers)
        if index
    )
    sizes = "".join(
        f'<option value="{size}"{" selected" if size == _DEFAULT_PAGE_SIZE else ""}>'
        f"{size} per page</option>"
        for size in _PAGE_SIZES
    )
    return (
        '<div class="lc-toolbar" role="search" aria-label="Filter requirements" hidden>'
        '<input type="search" class="lc-search" placeholder="Search ID or title" '
        'aria-label="Search requirements by ID or title">'
        + _select("Group", "lc-scope-", [("", "All groups"), *scopes])
        + _select("Verification", "lc-state-", [("", "Any verification"), *states])
        + _select("Links", "lc-", links)
        + '<details class="lc-columns"><summary>Columns'
        ' <span class="lc-columns-shown"></span></summary>'
        f'<div class="lc-columns-menu">{columns}</div></details>'
        '<select class="lc-page-size" aria-label="Rows per page" '
        f'data-default="{_DEFAULT_PAGE_SIZE}">{sizes}'
        '<option value="0">All rows</option></select>'
        '<button type="button" class="lc-reset">Reset</button>'
        '<span class="lc-count" aria-live="polite"></span>'
        "</div>"
    )


class _Renderer:
    """Renders the views of one document."""

    def __init__(self, app, fromdocname, needs):
        self._app = app
        self._fromdocname = fromdocname
        self._needs = needs
        self.stats = Statistics(needs)

    def cell(self, need, field):
        """Render ``need[field]`` as a table cell, with IDs linked to the need."""
        make_ref = field == "id"
        return row_col_maker(
            self._app, self._fromdocname, self._needs, need, field, make_ref=make_ref
        )

    def implementation_table(self, node):
        """The requirements listed for a language and their code links."""
        language = Language[node["language"].upper()]
        requirements = sorted(
            self.stats.implementation(language),
            key=lambda r: (r.scope.title, not r.links_in(language), r.need["id"]),
        )
        rows = []
        for requirement in requirements:
            links = requirement.links_in(language)
            row = nodes.row()
            row += _entry(nodes.Text(requirement.scope.title))
            row += _entry(
                _badge("good", "implemented")
                if links
                else _badge("critical", "missing")
            )
            row += self.cell(requirement.need, "id")
            row += self.cell(requirement.need, "title")
            row += _entry(*_joined([_code_link(link) for link in links]))
            rows.append(row)
        headers = ("Component", "Status", "ID", "Title", "Code links")
        return [_table(headers, rows, "lc-implementation-table")]

    def verification_table(self, node):
        """The requirements of a scope, their verification state and tests."""
        requirements = sorted(
            self.stats.in_scope(SCOPES[node["scope"]]),
            key=lambda r: (r.state, r.need["id"]),
        )
        rows = []
        for requirement in requirements:
            languages = dict.fromkeys(
                language
                for test in requirement.tests
                for language in test_languages(test)
            )
            row = nodes.row()
            row += _entry(_badge(_tone(requirement.state), requirement.state.label))
            row += self.cell(requirement.need, "id")
            row += self.cell(requirement.need, "title")
            row += _entry(_results_text(requirement.results))
            row += _entry(
                *[
                    _chip(language.label)
                    for language in Language
                    if language in languages
                ]
            )
            rows.append(row)
        headers = ("Status", "ID", "Title", "Tests", "Languages")
        return [_table(headers, rows, "lc-verification-table")]

    def test_table(self, node):
        """The linked tests with one result."""
        wanted = TestResult[node["result"].upper()]
        tests = sorted(
            (test for test in self.stats.tests if TestResult.of(test) is wanted),
            key=lambda test: (test.get("file") or "", test.get("name") or ""),
        )
        rows = []
        for test in tests:
            name = test.get("name") or test["id"]
            url = test.get("external_url")
            row = nodes.row()
            row += _entry(
                nodes.reference("", name, refuri=url) if url else nodes.Text(name)
            )
            row += _entry(_badge(wanted.tone, test.get("result", "")))
            row += _entry(*[_chip(language.label) for language in test_languages(test)])
            row += self.cell(test, "fully_verifies")
            row += self.cell(test, "partially_verifies")
            row += self.cell(test, "test_type")
            rows.append(row)
        headers = (
            "Test",
            "Result",
            "Language",
            "Fully verifies",
            "Partially verifies",
            "Test type",
        )
        return [_table(headers, rows, "lc-test-table")]

    def traceability_table(self, node):
        """One row per requirement with every kind of link, ordered by scope and ID."""
        headers = ("Requirement", *(column.title for column in COLUMNS), "Verification")
        rows = []
        for scope in SCOPES.values():
            requirements = sorted(
                self.stats.in_scope(scope), key=lambda r: r.need["id"]
            )
            for requirement in requirements:
                row = nodes.row(classes=_row_classes(scope, requirement))
                entry = self.cell(requirement.need, "id")
                entry += nodes.paragraph(
                    "", requirement.need["title"], classes=["lc-req-title"]
                )
                row += entry
                for column in COLUMNS:
                    row += _entry(*_link_cell(column, requirement))
                row += _entry(_badge(_tone(requirement.state), requirement.state.label))
                rows.append(row)
        table = _table(headers, rows, "lc-traceability-table")
        if not rows:
            return [table]
        filterable = nodes.container(classes=["lc-filterable"])
        filterable += [
            _raw(_toolbar(headers)),
            table,
            _raw('<nav class="lc-pager" aria-label="Table pages" hidden></nav>'),
            _raw('<p class="lc-no-match" hidden>No requirement matches.</p>'),
            _raw(_TABLE_SCRIPT),
        ]
        return [filterable]

    def render(self, node):
        """Return the nodes replacing the placeholder ``node``."""
        charts = {
            "overview": _overview,
            "implementation-chart": _implementation_chart,
            "verification-chart": _verification_chart,
            "test-results-chart": _test_results_chart,
        }
        if node["view"] in charts:
            return [_raw(charts[node["view"]](self.stats))]
        return getattr(self, node["view"].replace("-", "_"))(node)


_VIEW_OPTIONS = {
    "traceability-table": None,
    "overview": None,
    "implementation-chart": None,
    "implementation-table": "language",
    "verification-chart": None,
    "verification-table": "scope",
    "test-results-chart": None,
    "test-table": "result",
}


class requirements_statistics(nodes.General, nodes.Element):
    """Placeholder node, replaced by the rendered view in ``_render``."""


class RequirementsStatisticsDirective(SphinxDirective):
    """The ``requirements-statistics`` directive, whose argument names the view."""

    required_arguments = 1
    option_spec = {
        "language": lambda argument: directives.choice(argument, ("cpp", "rust")),
        "scope": lambda argument: directives.choice(argument, tuple(SCOPES)),
        "result": lambda argument: directives.choice(argument, ("failed", "skipped")),
    }

    def run(self):
        """Check the view and its option, and emit a placeholder."""
        view = self.arguments[0]
        if view not in _VIEW_OPTIONS:
            raise self.error(
                f"Unknown view {view!r}, expected one of {', '.join(_VIEW_OPTIONS)}."
            )
        option = _VIEW_OPTIONS[view]
        if option and option not in self.options:
            raise self.error(f"The view {view!r} needs the option :{option}:.")
        return [requirements_statistics(view=view, **self.options)]


def _render(app, doctree, fromdocname):
    """Replace all placeholder nodes in ``doctree`` by the rendered views.

    Connected to ``doctree-resolved``, which runs after all needs have been
    collected and their backlinks resolved. The style sheet is added once,
    in front of the first view.
    """
    placeholders = list(doctree.findall(requirements_statistics))
    if not placeholders:
        return
    renderer = _Renderer(app, fromdocname, SphinxNeedsData(app.env).get_needs_view())
    for index, node in enumerate(placeholders):
        rendered = renderer.render(node)
        node.replace_self([_raw(_STYLE), *rendered] if index == 0 else rendered)


def setup(app):
    """Register the directive, its placeholder node and the render hook."""
    app.add_node(requirements_statistics)
    app.add_directive("requirements-statistics", RequirementsStatisticsDirective)
    app.connect("doctree-resolved", _render)
    return {"parallel_read_safe": True, "parallel_write_safe": True}


# The status colours are fixed in both themes. Marks carry them, and text keeps
# the theme's ink. Every status colour comes with an icon and a label.
_STYLE = """<style>
:root {
  --lc-good: #0aac23; --lc-warning: #fbb315; --lc-critical: #dc3c3d;
  --lc-neutral: #a3a3a3; --lc-accent: #257de0;
  --lc-ink: var(--pst-color-text-base, #191919);
  --lc-ink-muted: var(--pst-color-text-muted, #666666);
  --lc-line: var(--pst-color-border, #e7e7e7);
  --lc-surface: var(--pst-color-background, #ffffff);
}
html[data-theme="dark"] { --lc-neutral: #6b6b6b; --lc-accent: #338ced; }
.lc-good { --lc-tone: var(--lc-good); --lc-icon: "\\2713"; }
.lc-warning { --lc-tone: var(--lc-warning); --lc-icon: "\\25D0"; }
.lc-critical { --lc-tone: var(--lc-critical); --lc-icon: "\\2715"; }
.lc-neutral { --lc-tone: var(--lc-neutral); --lc-icon: "\\2013"; }
.lc-accent { --lc-tone: var(--lc-accent); }
.lc-stats { margin: 0.75rem 0 1.5rem; color: var(--lc-ink); }

.lc-tiles { display: grid; grid-template-columns: repeat(auto-fit, minmax(12rem, 1fr)); gap: 0.75rem; }
.lc-tile { border: 1px solid var(--lc-line); border-radius: 0.5rem; padding: 0.85rem 1rem; }
.lc-tile-label { font-size: 0.8rem; color: var(--lc-ink-muted); }
.lc-tile-value { font-size: 2rem; font-weight: 600; line-height: 1.25; margin-bottom: 0.4rem; }
.lc-tile-note { font-size: 0.78rem; color: var(--lc-ink-muted); margin-top: 0.45rem; line-height: 1.5; }

.lc-rows { display: grid; grid-template-columns: minmax(9rem, max-content) 1fr 3.5rem;
  align-items: center; gap: 0.7rem 1rem; }
.lc-row-name { font-size: 0.9rem; line-height: 1.3; }
.lc-row-note { display: block; font-size: 0.75rem; color: var(--lc-ink-muted); }
.lc-row-figure { text-align: right; font-size: 0.9rem; font-variant-numeric: tabular-nums; }
.lc-col-head { font-size: 0.75rem; color: var(--lc-ink-muted); margin-bottom: -0.4rem; }
@media (max-width: 40rem) {
  .lc-rows { grid-template-columns: 1fr 3rem; }
  .lc-row-name { grid-column: 1 / -1; margin-bottom: -0.4rem; }
  .lc-rows > div:empty { display: none; }
}

.lc-meter { display: block; height: 0.75rem; border-radius: 4px; position: relative;
  background: color-mix(in srgb, var(--lc-accent) 20%, transparent); }
.lc-meter > span { display: block; height: 100%; background: var(--lc-accent);
  border-radius: 0 4px 4px 0; }
.lc-tile .lc-meter, .lc-stack-thin { height: 0.5rem; }

.lc-stack, .lc-segbar { display: flex; gap: 2px; }
.lc-stack { height: 1.25rem; }
.lc-seg { position: relative; min-width: 3px; background: var(--lc-tone); }
.lc-seg:last-child { border-radius: 0 4px 4px 0; }
.lc-stack-thin .lc-seg:first-child { border-radius: 4px 0 0 4px; }
.lc-stack-thin .lc-seg:last-child { border-radius: 0 4px 4px 0; }
.lc-stack-thin .lc-seg:only-child { border-radius: 4px; }
.lc-segbar { height: 1.75rem; }
.lc-block { position: relative; min-width: 4px; border-radius: 4px; background: var(--lc-tone);
  display: flex; align-items: center; padding: 0 0.5rem; color: #ffffff;
  font-size: 0.8rem; font-weight: 600; font-variant-numeric: tabular-nums; }
.lc-block.lc-warning, .lc-block.lc-neutral { color: #0b0b0b; }
html[data-theme="dark"] .lc-block.lc-neutral { color: #ffffff; }

.lc-legend { display: flex; flex-wrap: wrap; gap: 0.3rem 1.25rem; margin: 0.6rem 0;
  font-size: 0.8rem; color: var(--lc-ink-muted); }
.lc-key { display: inline-flex; align-items: center; gap: 0.4rem; }
.lc-key::before { content: ""; width: 0.75rem; height: 0.75rem; border-radius: 3px;
  background: var(--lc-tone); }

[data-tip]:hover::after, [data-tip]:focus-visible::after {
  content: attr(data-tip); position: absolute; z-index: 10; bottom: calc(100% + 6px);
  left: 50%; transform: translateX(-50%); white-space: nowrap; pointer-events: none;
  padding: 0.25rem 0.5rem; border-radius: 4px; font-size: 0.75rem; font-weight: 500;
  background: var(--lc-ink); color: var(--lc-surface); }
[data-tip]:focus-visible { outline: 2px solid var(--lc-ink); outline-offset: 2px; }

.lc-badge { display: inline-flex; align-items: center; gap: 0.35rem; white-space: nowrap;
  padding: 0.05rem 0.55rem 0.05rem 0.2rem; border-radius: 999px; font-size: 0.8rem;
  color: var(--lc-ink); background: color-mix(in srgb, var(--lc-tone) 14%, transparent); }
.lc-badge::before { content: var(--lc-icon); display: inline-grid; place-items: center;
  width: 1rem; height: 1rem; border-radius: 50%; background: var(--lc-tone);
  color: #ffffff; font-size: 0.65rem; font-weight: 700; line-height: 1; }
.lc-badge.lc-warning::before { color: #0b0b0b; }
.lc-chip { display: inline-block; padding: 0 0.4rem; margin-right: 0.25rem;
  border: 1px solid var(--lc-line); border-radius: 4px; font-size: 0.72rem;
  color: var(--lc-ink-muted); white-space: nowrap; }
.lc-muted { color: var(--lc-ink-muted); }
table.lc-traceability-table td:not(:first-child) { white-space: nowrap; }
p.lc-req-title { margin: 0.1rem 0 0; font-size: 0.78rem; color: var(--lc-ink-muted); }
table.lc-table td { vertical-align: top; }
table.lc-table .reference { overflow-wrap: anywhere; }
table.lc-implementation-table td:nth-child(5) { font-family: var(--pst-font-family-monospace);
  font-size: 0.8rem; }

.lc-filterable [hidden] { display: none !important; }
/* The theme clips cards, which would cut the column menu of a short table. */
.bd-content details.sd-card.lc-dropdown { overflow: visible; }
.lc-toolbar { display: flex; flex-wrap: wrap; align-items: center; gap: 0.5rem;
  margin: 0.75rem 0 0.5rem; font-size: 0.85rem; color: var(--lc-ink);
  scroll-margin-top: calc(var(--pst-header-height, 4rem) + 0.5rem); }
html[data-theme="dark"] :is(.lc-toolbar, .lc-pager) { color-scheme: dark; }
.lc-toolbar input, .lc-toolbar select, .lc-toolbar button, .lc-columns > summary {
  font: inherit; color: var(--lc-ink); background: var(--lc-surface); min-height: 2rem;
  border: 1px solid var(--lc-line); border-radius: 6px; padding: 0.25rem 0.6rem; }
.lc-toolbar :is(input, select, button, summary):focus-visible {
  outline: 2px solid var(--lc-accent); outline-offset: 1px; }
.lc-toolbar input.lc-search { flex: 1 1 14rem; min-width: 10rem; }
.lc-toolbar button, .lc-columns > summary { cursor: pointer; }
.lc-columns { position: relative; }
.lc-columns > summary { list-style: none; display: inline-flex; align-items: center;
  gap: 0.3rem; white-space: nowrap; }
.lc-columns > summary::-webkit-details-marker { display: none; }
.lc-columns > summary::after { content: "\\25BE"; color: var(--lc-ink-muted); }
.lc-columns-shown { color: var(--lc-ink-muted); font-variant-numeric: tabular-nums; }
.lc-columns-menu { position: absolute; z-index: 20; top: calc(100% + 4px); left: 0;
  display: grid; gap: 0.4rem; padding: 0.6rem 0.8rem; background: var(--lc-surface);
  border: 1px solid var(--lc-line); border-radius: 6px;
  box-shadow: 0 4px 12px rgb(0 0 0 / 0.15); }
.lc-columns-menu label { display: flex; align-items: center; gap: 0.45rem;
  white-space: nowrap; cursor: pointer; }
.lc-columns-menu input { min-height: 0; accent-color: var(--lc-accent); }
.lc-count { margin-left: auto; color: var(--lc-ink-muted); font-variant-numeric: tabular-nums; }
.lc-no-match { color: var(--lc-ink-muted); }
.lc-pager { display: flex; flex-wrap: wrap; align-items: center; gap: 0.35rem;
  margin: 0.5rem 0 0.75rem; font-size: 0.85rem; color: var(--lc-ink); }
.lc-pager button { font: inherit; color: var(--lc-ink); background: var(--lc-surface);
  min-width: 2rem; min-height: 2rem; padding: 0.2rem 0.55rem; cursor: pointer;
  border: 1px solid var(--lc-line); border-radius: 6px; font-variant-numeric: tabular-nums; }
.lc-pager button[aria-current="page"] { border-color: var(--lc-accent); font-weight: 600;
  background: color-mix(in srgb, var(--lc-accent) 16%, var(--lc-surface)); }
.lc-pager button:disabled { cursor: default; opacity: 0.45; }
.lc-pager button:focus-visible { outline: 2px solid var(--lc-accent); outline-offset: 1px; }
.lc-pager-gap { padding: 0 0.15rem; color: var(--lc-ink-muted); }
.lc-pager-range { margin-left: auto; color: var(--lc-ink-muted); font-variant-numeric: tabular-nums; }
</style>"""

# Search, filters, column choice and pages of the traceability table. Each copy
# of the script sets up the table it follows, so the view may appear more than once.
_TABLE_SCRIPT = """<script>
(function () {
  const root = document.currentScript.closest(".lc-filterable");
  const table = root.querySelector("table.lc-traceability-table");
  const rows = Array.from(table.tBodies[0].rows);
  const toolbar = root.querySelector(".lc-toolbar");
  const search = toolbar.querySelector(".lc-search");
  const filters = Array.from(toolbar.querySelectorAll(".lc-filter"));
  const toggles = Array.from(toolbar.querySelectorAll(".lc-columns input"));
  const columns = toolbar.querySelector(".lc-columns");
  const pageSize = toolbar.querySelector(".lc-page-size");
  const pager = root.querySelector(".lc-pager");
  let page = 1;

  function matches(row, wanted, terms) {
    const text = row.cells[0].textContent.toLowerCase();
    return wanted.every((name) => row.classList.contains(name))
      && terms.every((term) => text.includes(term));
  }

  // The first and the last page and the neighbours of the current one, null for a gap.
  function pageNumbers(pages) {
    const numbers = [...new Set([1, page - 1, page, page + 1, pages])]
      .filter((number) => number >= 1 && number <= pages)
      .sort((a, b) => a - b);
    return numbers.flatMap((number, index) =>
      index && number - numbers[index - 1] > 1 ? [null, number] : [number]);
  }

  function element(tag, className, text) {
    const node = document.createElement(tag);
    node.className = className;
    node.textContent = text;
    return node;
  }

  function pagerButton(text, target, label, disabled, current) {
    const button = element("button", "", text);
    button.type = "button";
    button.dataset.page = String(target);
    button.disabled = disabled;
    button.setAttribute("aria-label", label);
    if (current) button.setAttribute("aria-current", "page");
    return button;
  }

  function renderPager(pages, first, last, total) {
    pager.hidden = pages < 2;
    if (pager.hidden) {
      pager.replaceChildren();
      return;
    }
    const items = [pagerButton("‹ Previous", page - 1, "Previous page", page === 1, false)];
    for (const number of pageNumbers(pages)) {
      items.push(number === null
        ? element("span", "lc-pager-gap", "…")
        : pagerButton(String(number), number, "Page " + number, false, number === page));
    }
    items.push(pagerButton("Next ›", page + 1, "Next page", page === pages, false));
    items.push(element("span", "lc-pager-range", (first + 1) + "–" + last + " of " + total));
    pager.replaceChildren(...items);
  }

  function apply() {
    const terms = search.value.toLowerCase().split(/\\s+/).filter(Boolean);
    const wanted = filters.filter((f) => f.value).map((f) => f.dataset.prefix + f.value);
    const matched = rows.filter((row) => matches(row, wanted, terms));
    const size = Number(pageSize.value) || Math.max(matched.length, 1);
    const pages = Math.max(1, Math.ceil(matched.length / size));
    page = Math.min(Math.max(page, 1), pages);
    const first = (page - 1) * size;
    const last = Math.min(first + size, matched.length);
    rows.forEach((row) => { row.hidden = true; });
    matched.slice(first, last).forEach((row) => { row.hidden = false; });
    for (const toggle of toggles) {
      for (const row of table.rows) {
        row.cells[Number(toggle.dataset.column)].hidden = !toggle.checked;
      }
    }
    const visible = toggles.filter((toggle) => toggle.checked).length;
    toolbar.querySelector(".lc-columns-shown").textContent = visible + "/" + toggles.length;
    toolbar.querySelector(".lc-count").textContent =
      matched.length + " of " + rows.length + " requirements";
    root.querySelector(".lc-no-match").hidden = matched.length > 0;
    renderPager(pages, first, last, matched.length);
  }

  // Other filters or another page size start at the first page, a column choice does not.
  function onControl(event) {
    if (!columns.contains(event.target)) page = 1;
    apply();
  }

  toolbar.addEventListener("input", onControl);
  toolbar.addEventListener("change", onControl);
  toolbar.querySelector(".lc-reset").addEventListener("click", () => {
    search.value = "";
    filters.forEach((filter) => { filter.value = ""; });
    toggles.forEach((toggle) => { toggle.checked = true; });
    pageSize.value = pageSize.dataset.default;
    page = 1;
    apply();
  });
  pager.addEventListener("click", (event) => {
    const button = event.target.closest("button");
    if (!button || button.disabled) return;
    page = Number(button.dataset.page);
    apply();
    const current = pager.querySelector('[aria-current="page"]');
    if (current) current.focus({ preventScroll: true });
    if (toolbar.getBoundingClientRect().top < 0) toolbar.scrollIntoView({ block: "start" });
  });
  document.addEventListener("click", (event) => {
    if (!columns.contains(event.target)) columns.open = false;
  });
  columns.addEventListener("keydown", (event) => {
    if (event.key !== "Escape") return;
    columns.open = false;
    columns.querySelector("summary").focus();
  });
  window.addEventListener("pageshow", apply);
  toolbar.hidden = false;
  apply();
})();
</script>"""
