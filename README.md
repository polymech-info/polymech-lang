# polymech-lang

Polymech content language. Authors write named Markdown fences and `@references`. The library parses and resolves them. It does not render media and it does not call a model while a page is opened.

Text generation (`ai`, and structured `excel` / `table` / `chart` prompts) runs through the existing `tanit-cli` on an explicit `run`. Image, video, speech, and the other media fences resolve their prompts here and wait for a host operation. A view never calls `tanit-cli`.

```text
pm-lang parse page.md
pm-lang resolve page.md --block brief --input language=de
pm-lang order page.md
pm-lang prepare page.md --block brief
pm-lang run page.md --block brief --dry-run
pm-lang run page.md --block brief
```

`run` starts `tanit-cli llm agent --no-tools --single-turn` and writes the resolved prompt on the child stdin. `--tanit` or the default `tanit-cli` selects the executable. JSON on stdout: success exits 0, a library error exits 1, usage exits 2.

`examples/<name>/page.md` holds the authoring samples. A folder may include `inputs.json` for caller variables. `npm run examples` parses each page and writes `page_result.md` beside it. `npm run examples -- pricing` runs one folder. `npm run examples:math` also executes the math page through `tanit-cli`. Blocks that still need another block's selected output stay as source fences. `npm test` writes the result files and does not call the model.

## Integration

The host links the static library. It does not spawn `pm-lang` and it does not compile `cli/`.

```cmake
if(NOT TARGET pm-lang-lib)
  add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/packages/polymech-lang
                   ${CMAKE_CURRENT_BINARY_DIR}/pm-lang-lib EXCLUDE_FROM_ALL)
endif()
target_link_libraries(${HOST_TARGET} PRIVATE pm-lang-lib)
```

Put that inside the feature flag that owns the caller. Link every host target that calls the library. The second target must see `if(NOT TARGET pm-lang-lib)`.

The host includes `pm/lang/lang.hpp`. Parsing a page does not execute it. The host passes caller inputs and selected block values into `resolve_block`, and maps `Error` onto its own status codes (`operator bool` is true on failure). A host that already has an in-process agent can ignore `prepare`'s `tanit-cli` argv and execute `Prepared::prompt` itself.

`npm run build:cpp:lang` and `npm run test:pm-lang` from the repo root exercise this package without building tanit.

Not linked yet: the Tanit host image. Commons is included from `packages/commons.cpp` (or linked when `pm::commons` already exists). The package does not `add_subdirectory` that sibling.
