# Guidelines for nbrust

## Determinism: the compiler must not guess

- The compiler must be as deterministic as possible.
- Do not add fallbacks that silently pick a default type, name, or behavior (for example, defaulting an unknown type to `int`, `i32`, or `void`, or inventing a C name when the real one is unknown).
- When the compiler cannot determine a type, name, or lowering, it must report a clear error on stderr that names the construct and the line, and exit with a non-zero status.
- Heuristic name matching (such as hardcoding `Option`, `Result`, `is_empty`, or `is_some`) should be replaced by resolved-type lookup. Where a resolved type is missing, emit an error instead of falling back.
