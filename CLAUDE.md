# Project Guidelines

## Coding Style

Follows the Google C++ Style Guide (https://google.github.io/styleguide/cppguide.html)
with the following modifications for naming conversions.

### Naming Conventions

- Variable Names (including arguments): snake\_case (e.g. `file\_path`)
- Local Variables: snake\_case preferred, camelCase acceptable. Must be consistent within function/file.
- Function Names: camelCase
- Type Names (class, struct, enum, enum class, typedef, using): PascalCase
- Concept Name: PascalCase
- Class Data Members: snake\_case with trailing underscore (e.g. `file\_path_`)
- Struct Data Members: snake\_case (same as reqular variables)
- Constant Names (constexpr, etc.): 'k' prefix + PascalCase (e.g. `kFilePath`)
- Enumerator Names: PascalCase
- Macros (discouraged): ALL\_CAPS\_WITH\_UNDERSCORES

**Notes:**
- Exceptions are allowed when aligning with STL or external library conventions (e.g., `begin()`, `end()`, `value\_type`)
- Clarity takes precedence over strict style guide compliance
- The `.clang-format` file handles code formatting; naming conventions are enforced through code review

### Comment Style

- Comments within source code should be written in English by default
- Use clear, concise English for inline comments
- Use either the `//` or `/* */` syntax, as long as you are consistent
  - While either syntax is acceptable, `//` is much more common
  - Be consistent with how you comment and what style you use where
- Keep comments up-to-date with code changes
