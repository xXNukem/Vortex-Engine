# C++17 maintenance guide

Use this guide for new and edited code in Vortex Engine, Wrath of Earth RE and In Extremis RE. The [architecture contract](architecture-contract.md) determines ownership. Preserve source compatibility, data layout and the caller's lifetime and threading guarantees. Keep the existing dependencies between the three projects.

## Names and scope

- Use `UpperCamelCase` for types. Vortex and Extremis normally use `lowerCamelCase` for functions and variables. Wrath of Earth normally uses `lower_snake_case` for functions and follows the enclosing type for fields. Keep related names consistent. Preserve exported names, external symbols and documented DOS identifiers.
- Give constants a unit or meaning, such as `frameTicks`, `palette_size` or `sampleRateHz`. Use `constexpr` for compile-time constants and `const` for immutable local results. Keep literal values next to a table or formula when a name would just repeat the value.
- Use the existing module namespace. Put translation-unit implementation details in an unnamed namespace. Keep local helpers, aliases and captures as narrow as practical. Avoid namespace-wide using directives in headers. Use a qualified name or a local using declaration for a repeated type.
- Make directions, phase, pitch, coordinate space and ownership explicit when two plausible readings would produce different behaviour. Short names suit small scopes, indices and established geometry formulas.

## Layout and includes

Use four spaces and aim for 110 columns. Separate decisions, state changes and error exits visually. Use braces for multi-line bodies, nested branches and conditionals with an `else` when ownership of the branch could be unclear. A short guard can stay on one line. Keep function braces attached in Vortex and Wrath of Earth. Extremis usually puts the opening brace of a function definition on the following line. Keep local tables and initializer lists aligned when that conveys their structure.

Include the matching header first when it exists. Group local headers, other component or SDK headers, then standard headers. Sort within independent groups. Preserve required ordering around configuration macros, platform declarations, generated headers and inclusion fragments. Include what a declaration or implementation uses. New ordinary headers have `#pragma once` and compile as the first include. An `.inc` or `.tpp` that depends on a surrounding definition is checked through its parent. Keep implementation-only dependencies out of public headers where the complete type is unnecessary.

## Ownership, errors and lifetime

- Prefer values for small inputs and returned results. Pass a borrowed, required large input by `const T&`. Use `T&` for required mutation and `T*` for a nullable borrowed object. Never keep a reference to a temporary, a relocated vector element or a callback argument beyond its lifetime.
- Use automatic storage, standard containers and existing resource owners. Use `std::unique_ptr` with the right deleter for exclusive ownership when needed. Use shared ownership only for a demonstrated shared lifetime. Close streams and release dependent GPU objects before their owner. Avoid throwing from destructors and across C callbacks.
- Initialize scalars and all meaningful aggregate fields. A zero value is valid only where the API defines it. Check dimensions and ranges **before** arithmetic, indexing and narrowing. Validate signed quantities before converting to unsigned. For byte formats, state signedness, endianness and the point of any required wrap or truncation.
- Follow the enclosing API's error convention. Check operation results, preserve the original diagnostic and consistent state on failure, and make retries safe. A failed replacement must preserve the previous usable resource when that is the published contract.

## Control flow and compatibility

Prefer a short guard before the main operation. Give meaningful intermediate results names. Extract a local function only for a coherent operation with a demonstrable benefit. Use a typed lambda for small local policy and templates where types genuinely vary. Capture borrowed data only within its lifetime. Keep simple operations transparent in hot paths.

Before consolidating two paths, compare their preconditions, units, rounding, overflow, draw order, tie breaks, accumulation, RNG calls, early exits and failure cleanup. Confirm equivalent callers with tests. Keep distinct DOS conventions visible in their existing owner. Comments should explain the invariant, historical constraint or measured tradeoff. Public contracts document input ranges, ownership, invalidation, failure and concurrency as needed.

Compile as standard C++17 without language extensions. Avoid variable-length arrays, designated initializers, implicit capture of structured bindings and assumptions about the width of `long` or signedness of `char`. Use the actual target macros and SDK. Test Clang, GCC and MSVC where available. A compatibility flag on another compiler supplies limited evidence.

## Review workflow

1. Save a clean test result and the exact source revision. Use the same input data and build options for the comparison.
2. Run the compiler with `-Wall -Wextra -Wpedantic` on Clang or GCC, or `/W4 /permissive-` on MSVC. Review signed conversions, shadowing and missing initialization separately. Keep third-party diagnostics distinct from project diagnostics.
3. Configure CMake with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON` where supported. Run `clang-tidy -p build/quality path/to/file.cpp` on the affected translation units. The repository's `.clang-tidy` selects correctness and maintenance checks. Clangd can also run the supported subset. Treat findings as prompts for a source review.
4. Use `clang-format --style=file --lines=20:45 path/to/file.cpp` to preview a selected range. On Xcode installations use `xcrun clang-format`. Review a diff before applying edits. Separate mechanical layout changes from corrections. Never bulk-format historical files to make a check green.
5. Exercise the affected tests, then the relevant consumer builds. Use a separate Debug build with `-fsanitize=address,undefined -fno-omit-frame-pointer` at compile time and the same sanitizers at link time. Preserve original image and timing oracles. Measure hot paths in paired Release runs. Finish with `git diff --check`.
