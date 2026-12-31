#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fail when the module graph has a cycle or an undeclared edge.

docs/layout.md owns the intended edges. This script is the machine-checked copy:
each module's `#include "pu/<module>/..."` prefixes must all be modules its CMake
target links (directly or through PUBLIC/INTERFACE closure).

Usage: pu_check_module_edges.py [--root DIR] [--graph]

  --graph  print the include graph and the declared-link graph, then exit 0.
"""

import argparse
import os
import re
import sys
from collections import defaultdict

# src/<module> -> CMake target that owns it.
MODULE_TARGETS = {
    "core": "pu_core",
    "llm": "pu_llm",
    "products": "pu_product_registry",
    "config": "pu_config",
    "session": "pu_session",
    "mcp": "pu_mcp",
    "tools": "pu_tools",
    "runtime": "pu_runtime",
    "serve": "pu_serve",
    "app": "pu_app",
    "cli": "pu_cli",
}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"pu/([A-Za-z0-9_]+)/')
LINK_RE = re.compile(r"target_link_libraries\(\s*([A-Za-z0-9_]+)\s+(.*?)\)", re.S)


def module_files(root, module):
    for base in (os.path.join(root, "src", module),
                 os.path.join(root, "include", "pu", module)):
        if not os.path.isdir(base):
            continue
        for dirpath, _, filenames in os.walk(base):
            for name in filenames:
                if name.endswith((".cpp", ".hpp", ".h")):
                    yield os.path.join(dirpath, name)


def include_edges(root):
    """module -> set of modules it includes headers from."""
    edges = defaultdict(set)
    for module in MODULE_TARGETS:
        for path in module_files(root, module):
            with open(path, errors="ignore") as handle:
                for line in handle:
                    match = INCLUDE_RE.match(line)
                    if match:
                        edges[module].add(match.group(1))
    return edges


def declared_target_links(root):
    """CMake target -> set of targets it names in target_link_libraries."""
    links = defaultdict(set)
    for dirpath, _, filenames in os.walk(os.path.join(root, "src")):
        for name in filenames:
            if name != "CMakeLists.txt":
                continue
            text = open(os.path.join(dirpath, name), errors="ignore").read()
            for match in LINK_RE.finditer(text):
                owner, body = match.group(1), match.group(2)
                for token in body.replace("\n", " ").split():
                    if token.startswith("pu_"):
                        links[owner].add(token)
    return links


def closure(links):
    """Transitive closure of the declared links (PUBLIC and PRIVATE alike:

    PRIVATE still resolves symbols at link time, and the check asks whether the
    header is reachable, which the direct edge already answers)."""
    out = defaultdict(set)
    for target in set(links) | {t for deps in links.values() for t in deps}:
        seen, queue = set(), list(links.get(target, ()))
        while queue:
            dep = queue.pop()
            if dep in seen:
                continue
            seen.add(dep)
            queue.extend(links.get(dep, ()))
        out[target] = seen
    return out


def cycles(graph):
    """Return one cycle as a list of nodes, or [] when the graph is acyclic."""
    state = {}  # 0 unvisited, 1 on stack, 2 done
    stack = []

    def visit(node, path):
        state[node] = 1
        path.append(node)
        for dep in sorted(graph.get(node, ())):
            if state.get(dep) == 1:
                return path[path.index(dep):] + [dep]
            if state.get(dep, 0) == 0:
                found = visit(dep, path)
                if found:
                    return found
        path.pop()
        state[node] = 2
        return []

    for node in sorted(graph):
        if state.get(node, 0) == 0:
            found = visit(node, [])
            if found:
                return found
    return []


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    parser.add_argument("--graph", action="store_true")
    args = parser.parse_args()

    includes = include_edges(args.root)
    targets = declared_target_links(args.root)
    reach = closure(targets)

    if args.graph:
        for module in sorted(MODULE_TARGETS):
            print(f"{module} includes -> {sorted(includes[module] - {module})}")
        print()
        for target in sorted(targets):
            print(f"{target} links -> {sorted(targets[target])}")
        return 0

    failures = []

    found = cycles({m: set(includes[m]) - {m} for m in includes})
    if found:
        failures.append("include cycle: " + " -> ".join(found))

    for module in sorted(MODULE_TARGETS):
        target = MODULE_TARGETS[module]
        reachable_targets = reach.get(target, set())
        for included in sorted(includes[module] - {module}):
            if included not in MODULE_TARGETS:
                if included != "build_config":
                    failures.append(
                        f"{module} includes unknown module pu/{included}/")
                continue
            if MODULE_TARGETS[included] not in reachable_targets:
                failures.append(
                    f"{module} ({target}) includes pu/{included}/ but does not "
                    f"link {MODULE_TARGETS[included]}")

    for failure in failures:
        print("error: " + failure, file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
