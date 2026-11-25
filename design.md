## Draft

## Idea - Tanit AI Markdown — implementation handover

**Status:** revised proposed v1 specification — named fences and @references · C++20 · desktop / Android / CMS-compatible

## 1. Objective

Extend ordinary Markdown with executable, versioned content blocks and document-scoped variables. Authors write prompts in the document; Tanit executes them through its existing infrastructure. The selected result replaces the prompt visually, while the original source and all retained versions remain editable.

A page may combine text, structured data, generated images, video, speech, existing files, spreadsheets, charts and other supported Tanit viewers. Results can become inputs to other blocks. A page may receive typed external variables from its caller, as well as defaults and configuration from YAML front matter.

**Non-goals:** another agent runtime, scripting language, provider SDK, workflow engine, office renderer, media pipeline or generic template engine. Reuse Tanit and its existing renderer/tool catalog. Opening a page must never silently execute a paid or privileged operation.

## 2. Authoring syntax — human-facing contract

**Decision:** the normal author writes a fence name, an optional result name, and ordinary language. Do not expose `id=`, `type=`, `format=`, `render=` or `{{...}}` in the primary syntax. Advanced configuration belongs in YAML or the visual block settings panel. This supersedes the previous attribute-based proposal; no compatibility parser is needed unless that syntax has actually shipped.

### Canonical example

~~~~markdown
---
title: Product campaign
product: Tanit
language: English
audience: Content creators
---

# @document.title

```ai description
Introduce @product to @audience.
Write in @language.
```

```image cover
Illustrate @description in a minimalist style.
```

```excel pricing
Suggest three subscription tiers for @product.
```

```chart
Show the monthly prices from @pricing.
```

## Listen to the introduction

```speech
@description
```

## Promotional video

```video
Use @cover as the opening frame.
Create a cinematic product introduction.
```
~~~~

The preview displays the selected response in place of each prompt. A block named `description`, `cover` or `pricing` exposes its selected output to subsequent blocks. Unnamed blocks remain runnable and versioned but are not addressable by authors until named.

### Fence grammar

```text
header     = keyword [whitespace name]
keyword    = registered lowercase ASCII fence keyword
name       = [A-Za-z_][A-Za-z0-9_]*
reference  = @name ( .field | [index] )*
field      = [A-Za-z_][A-Za-z0-9_]*
index      = nonnegative decimal integer
```

- Recognize only registered keywords, not every fenced language. Ordinary `cpp`, `json`, `python`, etc. remain code fences. Reserved fence keywords are listed in section 6. Unknown languages remain ordinary code; malformed headers of recognized keywords produce a diagnostic. A literal example containing reserved fences can be enclosed in a longer ordinary Markdown code fence.
- Named blocks and top-level variables share a namespace. Reject duplicate names and collisions; `document`, `input`, `blocks` and `meta` are reserved namespaces. Forward references are supported. Names are case-sensitive.
- v1 supports top-level fences only; do not silently activate fenced content nested in quotes/lists. Preserve unsupported nesting as ordinary code with an optional diagnostic.
- Named blocks bind to stable internal identities. Rename through the editor as an atomic source/reference update. Anonymous blocks have host-generated identities in the editor/state; preserve them across edits using source anchors and editor transactions. On ambiguous external edits or duplicate anonymous fences, do not guess version ownership; require reconciliation or naming. If persistent configuration or references are needed, name the block.

### Generation versus presentation

An ordinary prompt invokes a registered Tanit operation only after an explicit run. A body consisting **solely of one reference** is a deterministic direct-input form for viewer-capable keywords (`image`, `video`, `excel`, `table`, `chart`, `audio`, `pdf`, `view`, etc.), provided the value is compatible. It displays existing content without generation. An incompatible reference is a diagnostic, not an implicit request to generate or convert.

`speech` is deliberately different: it always means text-to-speech, even if the body is only `@description`. `ai` likewise means text generation; use normal Markdown `@description` or `view` to display an existing response. `transcribe` and other transformation operations retain explicit operation semantics. A prompt such as `Show the monthly prices from @pricing` in a chart block requests a Tanit-generated chart specification, not executable chart code. A chart block containing only `@pricing` can display a deterministic compatible chart when mapping is unambiguous or configured. Otherwise request axis selection; do not invent a chart mapping.

For cases where the distinction needs to be explicit, a named block can use `mode: generate` or `mode: view` in front matter. A view never calls an LLM; a generate override requires a registered operation and user authorization. An `audio` block can generate sound where supported or play an existing audio artifact; `speech` is the unambiguous TTS keyword.

## 3. Front matter and caller variables

Simple page variables are ordinary YAML keys. Keep the `ai` mapping for advanced settings only.

~~~~markdown
---
title: Launch kit
product: Tanit Media Toolbox
language: en
audience: Content creators
budget_eur: 500
features:
  - Screen recording
  - Voice editing
  - AI image generation
ai:
  version: 1
  defaults:
    model: fast
    auto: false
  blocks:
    cover:
      aspect: "16:9"
    video:
      duration: 5
      start_frame: "@cover"
    narration:
      voice: narrator
    brief:
      format: json
      schema: campaign_brief
  schemas:
    campaign_brief:
      type: object
      required: [headline, description, visual_direction, narration]
      properties:
        headline: {type: string}
        description: {type: string}
        visual_direction: {type: string}
        narration: {type: string}
---

# @document.title

```ai description
Introduce @product to @audience in @language.
Include @features.
```
~~~~

The settings UI edits `ai.blocks.<name>` through source-preserving document transactions, never a hidden competing settings store. Name an anonymous block when saving advanced settings for it. Advanced options may include `model`, `format`, `schema`, `renderer`, `mode`, `title`, `auto`, `max_tokens`, `temperature`, `aspect`, `duration`, `voice`, `source`, `start_frame`, `last_frame`, `x`, `y`. Validate against the registered operation/renderer; these names are a proposed public vocabulary, not verified Tanit tool argument names. No provider credentials in documents.

Caller example (illustrative IPC contract):

```json
{
  "page_uri": "project://campaign/launch.md",
  "inputs": {
    "language": "de",
    "audience": "small businesses",
    "budget_eur": 750,
    "reference_image": {
      "kind": "artifact",
      "uri": "asset://campaign/logo.png",
      "mime": "image/png"
    }
  }
}
```

| Reference | Resolution |
|---|---|
| `@product` / `@input.product` | Merged page input, with caller override |
| `@document.title` | Original front-matter title, or host-owned metadata |
| `@description` / `@blocks.description` | Selected generated result |
| `@brief.headline` | Structured result field |
| `@pricing.rows[0][1]` | Typed indexed value |
| `@meta.cover.version` | Host-owned metadata for the selected result |

All ordinary top-level YAML keys except `ai` and reserved namespaces are input defaults (including `title`); `@document` exposes original author metadata separately. Caller input replaces each matching top-level value as a whole, not recursively. New caller keys are permitted unless the page declares a stricter schema. Caller input cannot overwrite block names, reserved namespaces, host identity, permissions or operation configuration. Validate namespace collisions after merging. Document title remains unchanged by caller overrides to `@title`. `@document.id` and other host-owned metadata cannot be forged by YAML.

Host policy constrains every option. Named block configuration overrides page defaults which override app defaults; caller inputs are data only. Parse YAML only at the beginning after an optional UTF-8 BOM, using matching delimiter lines. Bound size/depth/aliases; reject duplicate keys, custom tags and unsupported scalar types. Preserve original YAML/comments when editing other content. Use documented scalar conversion; quote ambiguous values such as ratios.

## 4. Reference and binding semantics

`@name` is the author-facing reference syntax. References are parsed with a small deterministic scanner, not an LLM and not a general template language. Accept dot fields and numeric array indexes; no operators, calls, loops, interpolation of field names or arbitrary code. A dot is part of a reference only when followed by a valid field; a trailing sentence period remains punctuation. At the start of an identifier, require a token boundary so emails such as `name@example.com` and embedded identifiers do not become references. `\@name` explicitly escapes a literal reference; in Markdown source honor CommonMark escape processing. URLs, link destinations, raw HTML, inline code and ordinary code fences are not reference contexts. In prompt text, preserve literal email/URL tokens and support the same escape. Unknown references give a visible unresolved-binding diagnostic, not silent deletion or execution. Literal social handles can be escaped.

Resolve once from authored source, never recursively from substituted content. Missing, blocked, or stale upstream dependencies are reported explicitly. A user may intentionally use a stale selected version with an explicit policy/UI choice; do not silently treat it as fresh. Detect cycles before execution, including references in supported option values.

### Text versus typed media

- In a text prompt, text/scalars become text and structured values become bounded canonical JSON or an operation-specific table representation. Preserve typed data in the execution request as bindings as well. Enforce input budgets; fail or request a smaller selection rather than silently losing required rows.
- Artifact references are passed as authorized typed attachments, not base64 or guessed file paths. The text prompt can carry a safe label identifying the attachment. Tanit validates MIME, ownership and compatible argument slots.
- A phrase such as `Use @cover as the opening frame` stays human-readable. If the registered video operation supports a single image input and has a declared default role (`start_frame`), the adapter can bind that image deterministically. Otherwise use Tanit's existing authorized argument mapping or explicit `start_frame: "@cover"` in `ai.blocks`; reject ambiguous multi-artifact bindings. Do not infer provider capabilities from natural language.
- A whole-value reference in YAML options retains its original type. References embedded in option strings are permitted only in declared text options, not identifiers, credentials, tool names or permission settings. No implicit file reads or URL fetches.
- Ordinary Markdown references substitute escaped text in eligible text nodes; a whole generated Markdown block renders through a separate non-executable pass. Artifacts in ordinary prose display a safe label or authorized link; use a viewer fence for embedded media. Never turn generated strings into new AI blocks, new variable references, HTML scripts or tool requests.

## 5. Advanced examples

### A. Structured campaign with explicit media bindings

~~~~markdown
---
title: Launch kit
product: Tanit Media Toolbox
language: en
audience: Video creators
ai:
  blocks:
    brief:
      format: json
    hero:
      aspect: "16:9"
    poster:
      aspect: "9:16"
      source: "@hero"
    clip:
      start_frame: "@poster"
      aspect: "9:16"
      duration: 5
    narration:
      voice: narrator
---

# @document.title

```ai brief
Create a campaign brief for @product, targeting @audience.
Write in @language. Return headline, description,
visual_direction and narration.
```

## @brief.headline

@brief.description

```image hero
Illustrate @brief.visual_direction.
```

```image poster
Adapt @hero into a vertical promotional poster.
```

```video clip
Animate @poster with a gentle camera push-in.
```

```speech narration
@brief.narration
```

```ai captions
Write short social captions using @brief.description.
```
~~~~

A single text reference in an `image` block is not an existing image. To request generation, write `Illustrate @brief.visual_direction.` as above or explicitly set `mode: generate`. Speech receives existing narration through TTS, not a second text LLM request. Unsupported media parameters are reported rather than silently ignored.

### B. Pricing, spreadsheet and chart

~~~~markdown
---
product: Tanit
currency: EUR
tiers: [Free, Pro, Subscription]
ai:
  blocks:
    prices:
      x: Tier
      y: Monthly price
---

# Pricing proposal

```excel pricing
Suggest three subscription tiers for @product.
Use @tiers and show monthly prices in @currency.
```

## Overview

```table
@pricing
```

```chart prices
@pricing
```

## Analysis

```ai analysis
Analyze @pricing and suggest improvements.
```
~~~~

`excel pricing` with prose generates a validated table value; the spreadsheet-style viewer is the default presentation. `table` and `chart` with one compatible reference are views, not new generation. The author does not have to ask for JSON or specify column/row encoding: the operation adapter selects the structured output contract. A chart with prose can request a validated chart spec via Tanit when supported. Validate column IDs/types/row widths and chart axes. An actual XLSX workbook is distinct from an in-memory table: import through existing office capabilities, export only by explicit action. Do not silently evaluate untrusted spreadsheet formulas; write generated strings as literal text.

### C. Caller-supplied documents

~~~~markdown
---
title: Document review
ai:
  blocks:
    review:
      source: "@report"
---

# @document.title

```pdf
@report
```

```excel
@workbook
```

```ai review
Review @report. Extract the key findings and identify unsupported claims.
```

```ai summary
Write a one-page executive summary from @review.
```

```speech
@summary
```
~~~~

The caller supplies typed `report` and `workbook` artifacts. The `pdf` and `excel` views do not request an LLM. Document analysis is available only if Tanit exposes a suitable authorized operation or attachment path. Resolve paired-node references through the owning node and current grants. No document can grant itself access to arbitrary files.

### D. Original and generated media, alternative views

~~~~markdown
## Original

```image
@photo
```

## Edited

```image edited
Remove the background from @photo and preserve the subject.
```

## Download

```download
@edited
```
~~~~

Views use selected versions by default. Later, allow a pinned version in block settings for side-by-side comparison; do not change the global selection simply to view an old image. A view cannot reinterpret generated content as executable Markdown.

## 6. Reserved fence catalog

The author-facing keyword chooses a default behavior; internally retain separate operation, result contract and renderer fields. The table is a proposed catalog, not a claim that every operation currently exists in Tanit.

| Fence | Prompt body | Single compatible reference |
|---|---|---|
| `ai` | Generate text/Markdown or configured structured data | Generate text from referenced input |
| `excel` | Generate structured table | View table or workbook |
| `table` | Generate structured table | View table |
| `chart` | Generate validated chart spec via Tanit | Render chart from compatible data/spec |
| `image` | Generate/edit image | View image artifact |
| `video` | Generate/edit video | Play video artifact |
| `speech` | Synthesize speech from supplied text | Synthesize referenced text |
| `audio` | Generate/process audio if supported | Play audio artifact |
| `transcribe` | Transcribe authorized media with supplied instructions | Transcribe media artifact |
| `pdf`, `office`, `view`, `download` | No generation; require compatible reference | Existing renderer or download |
| `workflow` (later) | Run explicitly configured, approved XBlox operation | Typed input to approved workflow, not auto-execution |

Unknown/unavailable registered operations show an actionable diagnostic; never substitute a different paid operation. Register renderer-only fences separately from generation permissions. MIME and typed schema validation are authoritative. The viewer registry can select automatic renderers for general `view` blocks; don't add media codecs, another spreadsheet engine or a browser runtime to Markdown core. Ordinary `json` code fences remain code; structured output is configured through YAML or the editor UI.

## 7. Runtime and C++ interfaces

Keep the core provider-neutral and headless. A single adapter invokes Tanit operations through existing execution, billing, cancellation, permission and artifact infrastructure.

```cpp
struct ArtifactRef {
    std::string uri, mime, owning_node, revision;
};
using Value = std::variant<std::string, nlohmann::json, ArtifactRef,
                           std::vector<ArtifactRef>>;

struct BlockSpec {
    std::string id, name, keyword, operation, prompt, format, renderer;
    bool view_only = false;
    nlohmann::json options;
    std::vector<std::string> dependencies;
};

struct BlockVersion {
    std::string id, request_hash, created_at, model_alias;
    Value output;
    nlohmann::json dependency_versions;
};

struct ExecutionRequest {
    std::string page_id, block_id, run_id, operation;
    std::string resolved_prompt;
    nlohmann::json validated_options;
    // Typed values are delivered as bindings, not interpolated file paths.
    std::unordered_map<std::string, Value> bindings;
};
```

Illustrative types; reuse existing Tanit artifact, job and request types rather than duplicating them. Store arbitrary structured values as JSON but use typed records for orchestration. `Value` requires a tagged serialization contract to disambiguate JSON strings from Markdown and artifact objects. Use `std::span`, `std::string_view` for synchronous read-only inputs; owning snapshots across async boundaries. `std::stop_token` can bridge cancellation if the existing job system supports it. Do not introduce a new thread per block.

Pipeline:

```text
Markdown + YAML + caller variables
  -> parse/validate (no execution)
  -> block/variable registry + dependency DAG
  -> render cached selected versions
  -> direct views resolve without jobs; generation waits for explicit run
  -> user requests run / approved auto-run
  -> snapshot resolved values + options + dependency versions
  -> existing Tanit execution adapter
  -> progress / completion / artifact reference
  -> validate result -> persist immutable version
  -> select (if requested) -> invalidate downstream -> rerender
```

DAG can use ordinary adjacency lists and Kahn topological sorting, O(V+E), no graph library. A page-level **Run all** action computes order, shows missing bindings and a cost/operation preview, then executes independent ready blocks with bounded concurrency through Tanit. Errors block dependent execution, not unrelated branches. Default to executing missing/stale blocks only; explicit regenerate forces another version. A late response must not replace a newer selection or attach to an edited/deleted block; compare run ID and source revision before committing selection. Preserve late results only when their original block identity remains valid.

## 8. MD4C integration

MD4C is callback-based, not a persistent AST with reliable complete source ranges. `MD_BLOCK_CODE_DETAIL` exposes fence info and language; intercept `MD_BLOCK_CODE` and its text/leave callbacks. Collect code contents and the optional result name, preserve ordinary fences, and use the existing renderer for other Markdown nodes. Strip front matter before parsing while preserving source offsets. Do not patch/fork MD4C to implement a new syntax.

For source editing, maintain a small top-level fence scanner or reuse the editor's existing source range machinery; match MD4C's fence rules (indentation, backticks/tilde, closing length, EOF, CRLF, longer nested literal fences). Cross-check extracted source ranges with parser callbacks. Never infer source positions by searching for the rendered text: repeated blocks and normalized line endings make that ambiguous. Define offsets as UTF-8 bytes in C++ and convert to UTF-16 indices at the Android/editor boundary where required.

Text substitutions should be tokenized from eligible source/text contexts with escape awareness. Callback text chunks can split a reference; do not assume one callback equals a full token. Preserve untouched original source. Generated content uses a separate renderer invocation with executable extension handling disabled and raw HTML/unsafe schemes sanitized. Keep standard Markdown export compatible with non-Tanit readers.

## 9. Versions, state and storage

Suggested initial storage alongside page, using Tanit's existing VFS/asset store wherever possible:

```text
launch.md                  # human-authored source, prompts and front matter
launch.ai.json             # state, versions, selected IDs, dependency fingerprints
assets/                    # optional portable export of referenced media
```

Sidecar schema (example):

```json
{
  "schema_version": 1,
  "page_id": "page_01",
  "blocks": {
    "hero": {
      "selected": "v2",
      "versions": [
        {
          "id": "v2",
          "request_hash": "sha256:...",
          "dependencies": {"brief": "v3"},
          "output": {
            "kind": "artifact",
            "uri": "asset://page_01/hero/v2.png",
            "mime": "image/png"
          }
        }
      ]
    }
  }
}
```

Store resolved input fingerprints, selected upstream versions, operation/model configuration revision, prompt hash and artifact revision. Store full resolved prompts or input snapshots only if user policy permits; otherwise retain hashes and safe metadata. Hash a deterministic canonical encoding with an existing SHA-256 implementation; never hash raw struct memory. Content fingerprint is a stale/cache key, not a promise that nondeterministic generation is reproducible.

States: `empty`, `ready`, `queued`, `running`, `failed`, `cancelled`, `stale`, `blocked`. Staleness can coexist with a selected successful version; preserve its display while a retry is running. Retrying creates another immutable version; user selection changes downstream staleness without deleting prior versions. Manual edits can create a version with `origin=user_edit`. Failed runs do not destroy the previous result. If a source block is removed, keep recoverable version metadata until explicit cleanup. Atomic sidecar updates or existing document-store transactions; guard against concurrent editors and conflicting writes. Assets must not be pruned while selected or referenced by retained versions.

CMS/remote pages: page revision + sidecar revision must travel together; do not assume writable local filesystem. Reuse existing VFS access controls. For caller-specific variables, separate execution state by input fingerprint or invocation context to prevent one user's generated output from leaking into another user's page. Persist only intentionally shared results.

## 10. Editor behavior

A generated block should look like content first, not a permanent code cell. On hover/selection expose a small toolbar: sparkle/type, status, run/retry, previous/next version, version count, prompt editor, accept/select, open/export artifact. Show dependencies and stale badge in a compact details popover. Source mode shows original fence; preview mode displays selected output; published mode hides controls and never auto-runs by default. For long-running audio/video jobs, Tanit progress and cancellation should update the block without locking the page.

Exports: source Markdown (prompts preserved); resolved Markdown (selected text and standard image/file links, optional asset bundle); interactive Tanit document (source + sidecar + permitted assets). Use safe relative paths when bundling. Warn on unresolved/stale blocks before publication. Preserve other Markdown content byte-for-byte in source export.

## 11. Libraries and dependencies

**Core dependency list is intentionally small.** Proposed additions are conditional on what is already linked in Tanit; this handover is not a repository dependency audit.

| Library | Use | Decision |
|---|---|---|
| [MD4C](https://github.com/mity/md4c) (`md4c`, existing HTML renderer where applicable) | Markdown callback parser | Required, reuse existing |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) | YAML front matter parsing | Required if no existing YAML parser; choose one only |
| [nlohmann/json](https://github.com/nlohmann/json) | Typed dynamic values, sidecar, IPC, JSON Pointer internally | Required, reuse existing |
| C++20 STL | Scanner, reference tokenizer, DAG, containers, variants, filesystem abstraction, cancellation | Required, no additional dependency |
| Existing Tanit LLM/media execution and job APIs | All generation, tool permissions, progress, retries, billing | Required integration, not a new external library |
| Existing Tanit artifact/VFS/store and SHA-256 utility | Asset references, persistence, fingerprints | Required integration, reuse existing |
| Existing Tanit viewer registry | Image, video, audio, Excel, PDF, code, documents | Required integration, reuse existing |

Conditional only:

| Library | When needed |
|---|---|
| [libxlsxwriter](https://libxlsxwriter.github.io/) | Creating actual XLSX exports if Tanit lacks a writer. C library; not a reader or calculation engine. |
| [OpenXLSX](https://github.com/troldal/OpenXLSX) | Reading/editing existing XLSX files if current office tooling is inadequate. Do not add both spreadsheet libraries by default. |
| [nlohmann JSON Schema Validator](https://github.com/pboettch/json-schema-validator) | Local validation of arbitrary user-defined JSON schemas if existing Tanit structured-output validation is insufficient. Pin supported schema dialect and reject unsupported keywords. |
| Existing HTML sanitizer / host webview restrictions | Required safety capability if rendering HTML; use existing sanitizer or disable raw HTML in v1. No new HTML renderer necessary. |

Do **not** add Mustache/Inja, Lua, Boost.Graph, another Markdown parser, an additional LLM SDK, or a generic reactive framework. `@name` is a deliberately restricted reference syntax, not a template language. A small tokenizer and typed resolver suffice. Reuse existing crypto rather than adding another hashing library. Existing office-cli/anydoc/viewer functionality should be preferred to adding native spreadsheet dependencies. If a target has no spreadsheet viewer, show a table or download fallback; the core must remain usable.

Build: keep one ordinary C++20 module/target inside the existing Markdown package, with no provider or GUI dependencies. Pin dependency versions using the existing package mechanism; test MSVC, Linux and Android NDK builds, licenses, feature-off builds and binary size. No mandatory JS runtime; desktop WebView and Android native UI are adapters only.

## 12. Security and limits

- Parsing, opening, previewing, exporting or receiving a page must not execute blocks. Host-controlled auto-run is opt-in per trusted page and operation, with cost/concurrency limits.
- Generated text, JSON, imported Markdown and variable data never grant tool permissions or become recursively executable source. Disable arbitrary code, command evaluation, template includes, remote fetch and filesystem traversal in variable resolution.
- Validate artifact ownership, MIME, capability scope and URI schemes before access; use the existing Tanit broker. No credentials in front matter, saved prompts, URLs, version metadata or logs.
- Bound source size, block count, YAML expansion/depth, reference length/count, result size, graph edges, concurrent jobs and retained versions. Suggested initial limits: 2 MiB source, 256 blocks, 64 KiB front matter, 64 KiB per prompt, 128 references per block, concurrency 2, 20 retained versions per block; adapt to existing host limits. Media stays in the asset store. Never truncate identifiers or structured JSON silently.
- Treat generated HTML and links as untrusted. Use text cells for untrusted spreadsheet strings. Guard archive exports against traversal and symlinks. No executable HTML, macros or formula evaluation by default.
- Distinguish page-author permission from viewer permission on CMS. Executing operations with paid credits or external data requires the caller's authorization and scope, not the author's stored permissions.

## 13. Optional LLM document interaction — keep viewer-first

The Markdown runtime was initially a rendering surface. Do not require document tools for parsing, displaying, generating, or manually retrying blocks. Editor and chat may share a small document API later; all execution still routes through Tanit. Existing file tools suffice for offline source authoring where granted. Structured document tools are useful only for live state that file tools cannot safely address (selected version, caller inputs, running jobs, active block).

| Candidate tool | Scope |
|---|---|
| `document_inspect` | Compact active document ID/revision, inputs, named blocks, status and dependencies |
| `document_get` | Read one block's prompt, selected value or version metadata, bounded |
| `document_set` | Explicit input/prompt/config edit or version selection, revision checked |
| `document_execute` | Run named block(s) through the existing authorized Tanit job path |

Start with inspection and get if actual use warrants it; mutation and execution remain optional, progressively granted capabilities. Do not expose the entire page on every turn. Require explicit user intent for paid runs; preserve undo, scope, revision checks, typed artifacts, cancellation and normal permission controls. No tool automatically granted merely because a document is open. Defer structural patching, additional generation tools and general scripting.

## 14. Implementation slices and acceptance tests

1. **Parser and document model:** front matter, fences, keyword/name validation, persistent IDs, variables, diagnostics. Golden tests for CRLF, BOM, tilde/long fences, escaped @ references, email/URL literals, sentence punctuation, ordinary code, duplicate IDs, invalid YAML, invalid headers, unknown language fences, namespace collisions, round-trip editing.
2. **Text blocks and versions:** Tanit adapter, run/retry/select, sidecar, resolved export. Test failures, cancellation, reload, concurrent runs and source revisions. No execution on document open.
3. **Dependency graph:** forward refs, cycle errors, typed caller variables, transitive stale propagation, Run all, partial failure. Test same selected input, changed upstream version, deleted block, missing reference, type mismatch, late result, cross-caller isolation.
4. **Media and view adapters:** image, video, speech, typed attachments, existing file viewers, JSON/table/Excel. Test unsupported operation, denied artifact, paired node, streaming progress, MIME mismatch, no duplicate generation from multiple views. Verify single-reference viewer mode, incompatible artifact diagnostics, speech synthesis from a sole text reference, explicit generate mode and typed video bindings.
5. **CMS and publication:** static resolved export + portable assets, interactive save with revision checks, viewer permissions, no execution of received/generated content. Verify private outputs are not shared via sidecar or cache.
6. **Optional document tools:** only after the viewer workflow works; test revision conflicts, denied operations, bounded inspection and no execution merely from viewing.

### Suggested file layout

```text
markdown/ai/
  ai_document.hpp          # typed page/block/version contracts
  ai_parse.cpp             # front matter + MD4C integration + named fences
  ai_resolve.cpp           # variable lookup + dependencies
  ai_state.cpp             # versions, persistence, invalidation
  ai_run.cpp               # orchestration adapter to Tanit jobs
  ai_render.cpp            # render descriptors (not actual media rendering)
```

Keep UI controls in the existing editor/viewer frontend. Avoid another service or plugin hierarchy. The operation and renderer registries should be ordinary capability tables using existing Tanit registration data.

**Definition of done:** a user can author a Markdown page, pass caller variables, generate a text brief, derive a structured table, generate an image from the brief, create a video from the image, speak the brief, view/export the table as a spreadsheet, switch versions and see dependent blocks become stale — without rewriting source prompts, duplicating Tanit execution infrastructure or installing a new runtime.
