# Data flow

A page is Markdown plus named fences. Parsing and resolving never call a model. `run` and `render --run` are the only commands that talk to `tanit-cli`.

The input file's directory is the page root. `--root` moves created files. Links in the published page stay relative to `--out`, or to the input file when `--out` is omitted.

## Page to published Markdown

```mermaid
flowchart TD
  page["page.md"] --> parse["parse"]
  inputs["--inputs / --bind"] --> resolve
  parse --> resolve["resolve @references"]
  resolve --> order["order"]
  order --> prepare["prepare"]
  prepare --> text{"fence"}
  text -->|ai excel table chart| chat["POST /v1/chat/completions"]
  text -->|image speech video| file["tanit-cli file command"]
  text -->|view| skip["no backend"]
  chat --> selected["selected output"]
  file --> selected
  selected --> later["later fences"]
  later --> resolve
  selected --> render["render"]
  parse --> render
  render --> md["GitHub Markdown"]
  file --> disk["files under the page root"]
```

`order` is a dependency graph of block names. A view is listed, not executed. A cycle fails before any backend call.

## What reaches the agent

Front matter keys other than `ai` are inputs. They are also copied onto `document`, so `@document.title` still sees the authored value after a caller override. `--inputs` replaces a top-level key as a whole. `ai` is configuration: model, aspect, duration, voice. It is not prompt text.

A fence spills a variable into the user message only when the fence writes `@name`. The value is inserted as text. Scalars stay words. Structured values become JSON. The same value is kept on `Prepared.bindings`. The chat body does not send those bindings as a separate context object.

```mermaid
flowchart LR
  fm["front matter and --inputs"] --> merge["merged inputs"]
  fence["fence body"] --> scan["@references in that fence"]
  merge --> scan
  scan --> user["user message"]
  scan --> bindings["Prepared.bindings"]
  cfg["ai.blocks model"] --> request["chat model field"]
  user --> request
```

The system message is the fixed line `Reply with only the content the user requested.` Unreferenced keys stay out of the prompt.

## Text block

`ai`, `excel`, `table`, and `chart` use the loopback agent. `PM_LANG_TANIT_URL` defaults to `http://127.0.0.1:8097`. `PM_LANG_TANIT_KEY` defaults to `pm-lang-local`.

```mermaid
sequenceDiagram
  participant Author
  participant Lang as pm-lang
  participant Ready as GET /ready
  participant Agent as POST /v1/chat/completions
  Author->>Lang: run page.md --block article
  Lang->>Lang: parse, resolve @refs into the user message
  Lang->>Ready: probe
  alt server is down on loopback
    Lang->>Ready: spawn tanit-cli llm agent --serve --no-tools
  end
  Lang->>Agent: model, system line, user message
  Agent-->>Lang: choices[0].message.content
  Lang-->>Author: JSON output
```

`run` does not read `tanit-cli` stdout. A preset name in `model` selects that preset. `--dry-run` prints the request and does not connect.

## Image, speech, and video

These fences are file commands. The prompt is an argument or a temp script, not a chat completion. The published path is relative to the output page.

| Fence | Command | Published form | File |
|---|---|---|---|
| `image` | `tanit-cli create` | `![cover](cover.png)` | `<stem>.png` |
| `speech` | `tanit-cli audio tts` | a `speech` fence whose body is the path | `<stem>.mp3` |
| `video` | `tanit-cli video create` | a `video` fence whose body is the path | `<stem>.mp4` |

A named block uses its name as the stem. One unnamed block of a kind uses the keyword (`speech.mp3`). A video block that resolved an image artifact passes that file as `--start-frame`, then retries once without it if creation fails.

```mermaid
sequenceDiagram
  participant Author
  participant Lang as pm-lang
  participant Tanit as tanit-cli
  Author->>Lang: render page.md --run --root dir
  Lang->>Lang: run text blocks first, keep selected values
  Lang->>Tanit: create cover.png
  Tanit-->>Lang: image file
  Lang->>Tanit: audio tts narration.mp3
  Tanit-->>Lang: audio file
  Lang->>Tanit: video create --start-frame cover.png
  Tanit-->>Lang: video file
  Lang-->>Author: Markdown with relative paths
```

`render` without `--run` still writes those links. The files appear only after `--run`.

## Elsewhere

Planet-b-news uses two pages as the article backend.

```mermaid
sequenceDiagram
  participant News as planet-b-news
  participant Lang as pm-lang
  participant Agent as chat completions
  participant Files as tanit-cli files
  News->>Lang: run templates/article.md --block article
  Lang->>Agent: writer instructions plus referenced assignment fields
  Agent-->>News: article JSON
  News->>News: review on the chat server
  News->>Lang: render templates/broadcast.md --run
  Lang->>Files: cover.png, narration.mp3, clip.mp4
  Files-->>News: public/media/YYYY/MM/slug/
```

Discovery, selection, and review do not go through a language page. They post to the same agent server directly.
