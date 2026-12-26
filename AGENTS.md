# Markdown Table Editor: coordinated changes

These are separate implementations of one editing contract, not independent products.
Read [the local runbook](docs/RUNBOOK.md) and inspect the current default branches before editing.

- [Notepad++](https://github.com/krotname/NppMarkdownTableEditor/blob/master/src/MarkdownTableCore.cpp) — C++, branch `master`.
- [JetBrains](https://github.com/krotname/IdeaMarkdownTableEditor/blob/main/core/src/main/java/name/krot/markdowntable/core/MarkdownTableEngine.java) — Java (reference core), branch `main`.
- [VS Code](https://github.com/krotname/VsCodeMarkdownTableEditor/blob/main/src/core.ts) — TypeScript, branch `main`.
- [Product site](https://markdowntableeditor.ru/) — check examples and feature claims when behavior changes.

## Required for changes to shared behavior

Use [OpenSpec](openspec/specs/table-import/spec.md) for the import contract and run `openspec validate --specs --strict`. Before release, run Reversa discovery and depth inspection on the release revision; keep private findings outside the distribution.

1. Reproduce the bug across all three ports. Add a failing case in the [Java golden contract](https://github.com/krotname/IdeaMarkdownTableEditor/blob/main/core/src/test/resources/markdown-table-core-golden.json) and mirror it in `test-fixtures/markdown-table-core-golden.json` in both other ports. Preserve unrelated cases. Check output, errors and caret/selection where relevant.
2. Update all affected implementations in linked PRs. Do not patch a single port in isolation or fork the contract. For a host-only fix, document why the other ports need no change and check that the shared behavior is unchanged.
3. From the JetBrains checkout, run `python scripts/check-core-parity.py <npp-checkout> <vscode-checkout>` against the proposed revisions. This compares test data, not behavior. Run the actual suites too: JetBrains `./gradlew :core:test :core:corePerformance`, Notepad++ `msbuild Package.proj "/t:RunCoreSmokeTests;CorePerformance" /p:Configuration=Release /p:Platform=x64`, VS Code `npm ci && npm test` and `npm run test:e2e`. Follow each repository’s CI for host checks.
4. Record counterpart PRs or verified revisions, regression results and any host-specific exceptions. Check all three before merging; do not release a partial behavior change. Update both README languages and site examples when affected.
