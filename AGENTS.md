# Nearlighter

Nearlighter is a C++17 CPU path tracer for learning and experimentation, with a JSON scene renderer and a C++ library. See [README.md](README.md) for setup, usage, and the project layout.

## Skills

- Use `coding-style` when writing, refactoring, or reviewing code, including comment-only changes.
- Use `project-style` when designing or reviewing the repository layout, moving or naming files, or maintaining directory documentation.

## Project conventions

- Public headers live in `include/nearlighter/`, implementations in `src/nearlighter/`, and the CLI entry point in `src/main.cpp`. Keep the core and I/O interfaces distinct: `core.h` and `io.h` expose their respective modules. External consumers can use `nearlighter.h` and the CMake target `Nearlighter::Nearlighter`.
- Communicate with the user and write user-facing documentation in Chinese. Use plain English for commit messages and agent-facing technical notes. Keep explanations concrete and free of decoration. Use GitHub Flavored Markdown in responses.
- Before non-trivial implementation, agree on the design and relevant tradeoffs. For a large refactor, confirm the target layout and migration order. Preserve existing user changes.

## Build and verification

- From the repository root, configure with `cmake --preset debug`, build with `cmake --build --preset debug`, and run `ctest --preset debug`. See [tests/README.md](tests/README.md) for focused checks. Update the corresponding test description when its coverage changes or a test is added.
- Before changing BVH traversal, intersection, or sampling, establish a reproducible baseline. Use [scripts/README.md](scripts/README.md) and [benchmark/README.md](benchmark/README.md) for render comparisons and performance evaluation. Keep generated renders and build outputs out of commits.

## Stage plans

- For work covered by an agreed stage plan, start with the local index `ref/plans/README.md` and read the active plan in full. Keep execution steps in the session. Files under `ref/plans/archive/` record past decisions.
- Keep agreed plans in `ref/plans/`. Record objectives, scope, current gaps, design and naming decisions, tradeoffs, phases, dependencies, risks, and acceptance checks. Agree on material design changes before revising the plan or adding an addendum.
- Record progress, deviations, and verification in `ref/plans/status/`. Prefix plan, addendum, and status filenames with their creation date (`YYYY-MM-DD-`), record revisions inside the document, keep one undated `README.md` index, and archive superseded records.
