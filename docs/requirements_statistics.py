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

"""Sphinx extension behind the requirements statistics page.

The page uses the building blocks of docs-as-code and sphinx-needs. The filter
functions of this module select and count the needs for them, so that every
view counts the same requirements, code links and tests:

- ``score-report-bar`` (docs-as-code) draws the charts, with ``code_bar``,
  ``verification_bar`` or ``test_results_bar`` as its ``:filter-func:``.
- ``needtable`` (sphinx-needs) lists requirements and tests, with
  ``implementation_needs``, ``scope_needs`` or ``linked_tests`` as its
  ``:filter-func:``.
- The ``requirements-traceability-table`` directive renders the one view
  without a counterpart: one row per requirement with the number of its links
  of each kind. DataTables, which sphinx-needs ships, adds the search, sorting,
  pages and column choice.

The data comes from the traceability links that docs-as-code collects:

- ``source_code_link``: the ``req-Id:`` tags in the source code. The file
  extension decides the language (see ``Language``).
- ``fully_verifies_back`` / ``partially_verifies_back``: the ``testcase``
  needs created from the ``test.xml`` reports, with their ``result``.
"""

import html
import json
import re
from dataclasses import dataclass
from enum import Enum
from functools import cached_property

from docutils import nodes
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
    """The result of a test. The definition order is the order in the charts."""

    PASSED = "passed"
    FAILED = "failed"
    SKIPPED = "skipped"

    @classmethod
    def of(cls, test):
        """Return the result of a ``testcase`` need, counting ``disabled`` as skipped."""
        result = test.get("result", "")
        return cls(result) if result in ("passed", "failed") else cls.SKIPPED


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


def _count(states):
    """Return a dict with the number of occurrences of every state."""
    counts = {}
    for state in states:
        counts[state] = counts.get(state, 0) + 1
    return counts


# --- Filter functions for score-report-bar and needtable ---------------------
#
# Both call ``func(needs=..., results=..., arg1=..., ...)`` with the arguments
# of the ``:filter-func:`` call as strings. A chart fills ``results`` with one
# size per segment, a table with the needs to list.


def _arg(value):
    """Return a ``:filter-func:`` argument without whitespace and quotes."""
    return str(value).strip().strip("\"'")


def _statistics(needs):
    """Return the statistics of the needs a filter function gets, without need parts."""
    return Statistics({need["id"]: need for need in needs if not need.get("is_part")})


def code_bar(needs, results, arg1="", arg2="", **_):
    """Chart: the requirements of scope ``arg1`` with and without code in language ``arg2``."""
    language = Language[_arg(arg2).upper()]
    requirements = _statistics(needs).implementation(language, SCOPES[_arg(arg1)])
    linked = sum(1 for requirement in requirements if requirement.links_in(language))
    results.extend([linked, len(requirements) - linked])


def verification_bar(needs, results, arg1="", **_):
    """Chart: the requirements of scope ``arg1`` by verification state."""
    requirements = _statistics(needs).in_scope(SCOPES[_arg(arg1)])
    counts = _count(requirement.state for requirement in requirements)
    results.extend(counts.get(state, 0) for state in VerificationState)


def test_results_bar(needs, results, **_):
    """Chart: the tests that verify a requirement, by result."""
    counts = _count(TestResult.of(test) for test in _statistics(needs).tests)
    results.extend(counts.get(result, 0) for result in TestResult)


def implementation_needs(needs, results, arg1="", **_):
    """Table: the requirements listed for language ``arg1``, see ``IMPLEMENTATIONS``."""
    language = Language[_arg(arg1).upper()]
    results.extend(r.need for r in _statistics(needs).implementation(language))


def scope_needs(needs, results, arg1="", **_):
    """Table: the requirements of scope ``arg1``."""
    results.extend(r.need for r in _statistics(needs).in_scope(SCOPES[_arg(arg1)]))


def linked_tests(needs, results, arg1="", **_):
    """Table: the tests that verify a requirement and have the result ``arg1``."""
    wanted = TestResult[_arg(arg1).upper()]
    results.extend(t for t in _statistics(needs).tests if TestResult.of(t) is wanted)


# --- Traceability table ------------------------------------------------------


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

_STATE_TONES = {
    VerificationState.VERIFIED: "good",
    VerificationState.PARTLY_VERIFIED: "warning",
    VerificationState.NOT_VERIFIED: "critical",
}


def _raw(markup):
    """Wrap HTML markup into a node, which other builders ignore."""
    return nodes.raw("", markup, format="html")


def _badge(tone, text):
    """Return a status badge: an icon in the tone's colour and the text."""
    return nodes.inline("", text, classes=["lc-badge", f"lc-{tone}"])


def _entry(*children):
    """Return a table cell holding ``children`` in one paragraph."""
    return nodes.entry("", nodes.paragraph("", "", *children))


def _link_cell(column, requirement):
    """Return the nodes of a traceability table cell.

    Code: the number of code links, or a missing link where the language is
    expected. Tests: the number of linked tests, in the tone of their results,
    and for integration tests the implementations they exercise.
    """
    if not column.applies(requirement):
        return [nodes.inline("", "n/a", classes=["lc-muted"])]
    links = column.links(requirement)
    if column.language:
        return [_badge("good", str(len(links))) if links else _badge("critical", "0")]
    if not links:
        return [nodes.inline("", "–", classes=["lc-muted"])]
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
        *(
            nodes.inline("", language.label, classes=["lc-chip"])
            for language in Language
            if language in languages
        ),
    ]


def _slug(state):
    """Return the CSS name of a verification state, e.g. ``partly-verified``."""
    return state.name.lower().replace("_", "-")


def _row_classes(scope, requirement):
    """Return the classes the drop-downs filter a traceability table row by.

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
        f'<optgroup label="{html.escape(value)}">{_options(text)}</optgroup>'
        if isinstance(text, list)
        else f'<option value="{html.escape(value)}">{html.escape(text)}</option>'
        for value, text in options
    )


def _select(label, prefix, options):
    """Return a filter drop-down, matching rows with the class ``prefix + value``."""
    return (
        f'<select class="lc-filter" data-prefix="{html.escape(prefix)}" '
        f'aria-label="{html.escape(label)}">{_options(options)}</select>'
    )


def _filters():
    """Return the drop-downs that filter the table by group, verification and links.

    They stay hidden until the script runs, so they never show without working.
    """
    scopes = [(scope.key, scope.title) for scope in SCOPES.values()]
    states = [(_slug(state), state.label) for state in VerificationState]
    links = [("", "Any links")]
    for presence, label in (("has", "With"), ("lacks", "Without")):
        group = [(f"{presence}-{c.key}", f"{label} {c.title}") for c in COLUMNS]
        links.append((label, group))
    return (
        '<div class="lc-filters" hidden>'
        + _select("Group", "lc-scope-", [("", "All groups"), *scopes])
        + _select("Verification", "lc-state-", [("", "Any verification"), *states])
        + _select("Links", "lc-", links)
        + "</div>"
    )


def _traceability_table(app, fromdocname, needs):
    """One row per requirement with every kind of link, ordered by scope and ID."""
    headers = ("Requirement", *(column.title for column in COLUMNS), "Verification")
    tgroup = nodes.tgroup(cols=len(headers))
    # The HTML writer needs one colspec per column. The browser sets the widths.
    tgroup += [nodes.colspec() for _ in headers]
    tgroup += nodes.thead(
        "", nodes.row("", *(nodes.entry("", nodes.paragraph(text=h)) for h in headers))
    )
    tbody = nodes.tbody()
    statistics = Statistics(needs)
    for scope in SCOPES.values():
        for requirement in sorted(
            statistics.in_scope(scope), key=lambda r: r.need["id"]
        ):
            row = nodes.row(classes=_row_classes(scope, requirement))
            entry = row_col_maker(
                app, fromdocname, needs, requirement.need, "id", make_ref=True
            )
            entry += nodes.paragraph(
                "", requirement.need["title"], classes=["lc-req-title"]
            )
            row += entry
            for column in COLUMNS:
                row += _entry(*_link_cell(column, requirement))
            state = requirement.state
            row += _entry(_badge(_STATE_TONES[state], state.label))
            tbody += row
    tgroup += tbody
    table = nodes.table("", tgroup, classes=["lc-traceability-table"])
    script = _TABLE_SCRIPT.replace("COUNT_COLUMNS", json.dumps(list(range(1, 7))))
    container = nodes.container(classes=["lc-filterable"])
    container += [_raw(_STYLE + _filters()), table, _raw(script)]
    return container


class traceability_table(nodes.General, nodes.Element):
    """Placeholder node, replaced by the table in ``_render``."""


class TraceabilityTableDirective(SphinxDirective):
    """The ``requirements-traceability-table`` directive."""

    def run(self):
        """Emit a placeholder, rendered once all needs are resolved."""
        return [traceability_table()]


def _render(app, doctree, fromdocname):
    """Replace the placeholders in ``doctree`` by the traceability table.

    Connected to ``doctree-resolved``, which runs after all needs have been
    collected and their backlinks resolved.
    """
    placeholders = list(doctree.findall(traceability_table))
    if not placeholders:
        return
    needs = SphinxNeedsData(app.env).get_needs_view()
    for node in placeholders:
        node.replace_self(_traceability_table(app, fromdocname, needs))


def setup(app):
    """Register the directive, its placeholder node and the render hook."""
    app.add_node(traceability_table)
    app.add_directive("requirements-traceability-table", TraceabilityTableDirective)
    app.connect("doctree-resolved", _render)
    return {"parallel_read_safe": True, "parallel_write_safe": True}


# The colours of the docs-as-code verification report. Marks carry them, text
# keeps the theme's ink, and every colour comes with an icon and a label.
_STYLE = """<style>
.lc-good { --lc-tone: #37a12d; --lc-icon: "\\2713"; }
.lc-warning { --lc-tone: #f0a500; --lc-icon: "\\25D0"; }
.lc-critical { --lc-tone: #ca2828; --lc-icon: "\\2715"; }
.lc-neutral { --lc-tone: #6c757d; --lc-icon: "\\2013"; }
.lc-badge { display: inline-flex; align-items: center; gap: 0.35rem; white-space: nowrap;
  padding: 0.05rem 0.55rem 0.05rem 0.2rem; border-radius: 999px; font-size: 0.8rem;
  background: color-mix(in srgb, var(--lc-tone) 14%, transparent); }
.lc-badge::before { content: var(--lc-icon); display: inline-grid; place-items: center;
  width: 1rem; height: 1rem; border-radius: 50%; background: var(--lc-tone);
  color: #ffffff; font-size: 0.65rem; font-weight: 700; line-height: 1; }
.lc-chip { display: inline-block; padding: 0 0.4rem; margin-left: 0.25rem;
  border: 1px solid var(--pst-color-border); border-radius: 4px; font-size: 0.72rem;
  color: var(--pst-color-text-muted); white-space: nowrap; }
.lc-muted { color: var(--pst-color-text-muted); }
table.lc-traceability-table td { vertical-align: top; }
table.lc-traceability-table td:not(:first-child) { white-space: nowrap; }
p.lc-req-title { margin: 0.1rem 0 0; font-size: 0.78rem; color: var(--pst-color-text-muted); }
.lc-filters { display: flex; flex-wrap: wrap; gap: 0.5rem; margin: 0.5rem 0; }
.lc-filters select { font: inherit; font-size: 0.85rem; color: inherit; background: none;
  border: 1px solid var(--pst-color-border); border-radius: 4px; padding: 0.2rem 0.4rem; }
html[data-theme="dark"] .lc-filters { color-scheme: dark; }
</style>"""

# DataTables (shipped by sphinx-needs) searches, sorts, pages and hides columns.
# The script adds the drop-down filters and sorts the count columns by number.
_TABLE_SCRIPT = """<script>
(function () {
  const root = document.currentScript.closest(".lc-filterable");
  const table = root.querySelector("table.lc-traceability-table");
  const filters = Array.from(root.querySelectorAll(".lc-filter"));
  $.fn.dataTable.ext.search.push((settings, data, index) =>
    settings.nTable !== table || filters.every((filter) => !filter.value
      || settings.aoData[index].nTr.classList.contains(filter.dataset.prefix + filter.value)));
  const api = $(table).DataTable({
    dom: "lBfrtip",
    buttons: [{ extend: "colvis", text: "Columns" }, "copy", "excel", "pdf"],
    pageLength: 25,
    lengthMenu: [[10, 25, 50, 100, -1], [10, 25, 50, 100, "All"]],
    order: [],
    autoWidth: false,
    columnDefs: [{
      targets: COUNT_COLUMNS,
      render: (cell, type) => {
        if (type === "display") return cell;
        const text = $("<div>").html(cell).text().trim();
        if (type === "filter") return text;
        return text === "n/a" ? -1 : parseInt(text, 10) || 0;
      },
    }],
  });
  filters.forEach((filter) => filter.addEventListener("change", () => api.draw()));
  root.querySelector(".lc-filters").hidden = false;
})();
</script>"""
