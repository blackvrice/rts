# AGENTS.md

## Shared AI Agent Rules

- All AI agents working in this repository must follow this file.
- After completing any code change, review the scope with `git status`, commit the changed files, and push the current branch to the remote repository.
- After any code change, build the project and run the built executable/game before committing.
  - **IMPORTANT**: When building or configuring with CMake, ALWAYS use the CLion-bundled toolchain. CLion is a JetBrains Toolbox install, so it lives under the user profile, not `Program Files`:
    - cmake: `%LOCALAPPDATA%\Programs\CLion\bin\cmake\win\x64\bin\cmake.exe` (CMake 4.3)
    - ctest: `%LOCALAPPDATA%\Programs\CLion\bin\cmake\win\x64\bin\ctest.exe`
    - ninja: `%LOCALAPPDATA%\Programs\CLion\bin\ninja\win\x64\ninja.exe`
    - g++:   `%LOCALAPPDATA%\Programs\CLion\bin\mingw\bin\g++.exe`
  - Do NOT hardcode a CLion version number. If a path looks wrong, read `cmake-build-debug/CMakeCache.txt` — `CMAKE_COMMAND`, `CMAKE_CXX_COMPILER` and `CMAKE_MAKE_PROGRAM` record the paths of the last successful configure.
- If the build or run fails, inspect the errors and fix issues introduced by the change before committing or pushing.
- If the project cannot be run automatically, record the exact command attempted and the blocker in the final response.
- For every completed task, update or create a Markdown development note so future AI agents can understand what changed, why it changed, how it was verified, and any remaining follow-up.
- If there is no feature-specific document, use `DEVELOPMENT_LOG.md` for the Markdown development note and include it in the same commit as the related change.
- `docs/` is the single source of truth for design, rules and process. Read `docs/README.md` first; it maps every document.
- Before touching simulation code, read `docs/03-DETERMINISM.md`. It overrides every other document.
- Before writing code, follow `docs/09-CODING-STANDARDS.md`, including its review checklist.
- Keep `docs/08-SOURCE-MAP.md` updated when adding, moving, renaming, or removing source modules, folders, entry points, major runtime systems, or build/runtime ownership. It should explain the purpose of important folders, where headers and implementations live, which files are entry points, and which build/run commands are relevant.
- Keep `docs/06-DATA-SCHEMA.md` updated when changing the shape of anything under `data/`.
- When a decision is made or reversed (technology choice, format, architectural direction), add a new ADR under `docs/adr/` instead of editing an existing one.
- A refactoring commit must produce the same golden worldHash. A commit that intentionally changes gameplay must update the golden hash and say so in the commit message. See `docs/10-TESTING.md`.
- When editing code, add short comments for non-obvious logic, complex conditions, coordinate math, gameplay rules, or engine-specific assumptions.
- Do not add comments for obvious getters/setters, self-explanatory one-line code, or code whose intent is already clear from names.
- Do not revert existing changes made by the user or other tools unless explicitly asked.
