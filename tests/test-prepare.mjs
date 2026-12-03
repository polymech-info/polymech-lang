import { mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createAssert, finish, requireExe, run } from './commons.mjs';

requireExe();
const checks = createAssert();
const dir = mkdtempSync(join(tmpdir(), 'pm-lang-'));

const file = join(dir, 'page.md');
writeFileSync(file, `---
product: Tanit
ai:
  defaults:
    model: fast
  blocks:
    brief:
      model: writer
---
\`\`\`ai brief
Hello @product.
\`\`\`
\`\`\`image cover
Draw a cover.
\`\`\`
\`\`\`table show
@brief
\`\`\`
\`\`\`speech intro
@brief
\`\`\`
\`\`\`video reel
Move @cover.
\`\`\`
`);

const prepared = run(['prepare', file, '--block', 'brief']);
checks.assert(prepared.status === 0 && prepared.json && prepared.json.ok === true, 'prepare exits 0');
if (!prepared.json) console.error(prepared.stdout, prepared.stderr, prepared.spawnError);
checks.assert(prepared.json.runnable === true && prepared.json.operation === 'ai', 'an ai block uses the text backend');
checks.assert(prepared.json.prompt === 'Hello Tanit.', 'prepare resolves the prompt before execution');
checks.assert(prepared.json.model === 'writer', 'block model overrides the page default');
checks.assert(prepared.json.stdin === false && prepared.json.transport === 'http', 'text runs through the llm agent server');
checks.assert(prepared.json.args.includes('--serve') && prepared.json.args.includes('--no-tools'), 'the daemon is a no-tools agent server');
checks.assert(prepared.json.request && prepared.json.request.model === 'writer', 'the block model is the completion model');
checks.assert(Array.isArray(prepared.json.request.messages) && prepared.json.request.messages.some((message) => message.role === 'user' && message.content === 'Hello Tanit.'), 'the prompt is the chat user message');
checks.assert(!prepared.json.args.includes('Hello Tanit.') && !prepared.json.args.includes('writer'), 'the prompt and model stay off the command line');

const dry = run(['run', file, '--block', 'brief', '--dry-run', '--tanit', 'tanit-cli']);
checks.assert(dry.status === 0 && dry.json.dry_run === true && dry.json.prompt === 'Hello Tanit.', 'dry-run does not start tanit-cli');

const image = run(['prepare', file, '--block', 'cover']);
checks.assert(image.status === 0 && image.json.runnable === true && image.json.transport === 'file' && image.json.operation === 'image', 'an image block creates a file');
checks.assert(image.json.args.includes('create') && image.json.args.includes('--json'), 'image creation uses tanit-cli create');
checks.assert(image.json.prompt.includes('Draw a cover.') && !image.json.args.includes('Draw a cover.'), 'the image prompt is not a chat request');
const imageRun = run(['run', file, '--block', 'cover', '--tanit', 'pm-lang-missing.exe']);
checks.assert(imageRun.status === 1 && imageRun.json.code === 'spawn', 'a missing tanit-cli does not invent an image file');

const speech = run(['prepare', file, '--block', 'intro', '--bind', 'brief=Hello Tanit.']);
checks.assert(speech.status === 0 && speech.json.transport === 'file' && speech.json.operation === 'speech', 'a speech block creates an audio file');
checks.assert(speech.json.args.includes('tts') && speech.json.args.includes('--no-play'), 'speech uses tanit-cli audio tts');
checks.assert(speech.json.prompt.includes('Hello Tanit.') && !speech.json.args.includes('Hello Tanit.'), 'the spoken text is not a command argument');
const speechRun = run(['run', file, '--block', 'intro', '--bind', 'brief=Hello Tanit.', '--tanit', 'pm-lang-missing.exe']);
checks.assert(speechRun.status === 1 && speechRun.json.code === 'spawn', 'a missing tanit-cli does not invent an audio file');

const video = run(['prepare', file, '--block', 'reel', '--bind', 'cover=a still']);
checks.assert(video.status === 0 && video.json.transport === 'file' && video.json.operation === 'video', 'a video block creates a video file');
checks.assert(video.json.args.includes('video') && video.json.args.includes('create'), 'video uses tanit-cli video create');
checks.assert(!video.json.args.includes('Move @cover.') && !video.json.args.includes('a still'), 'the video prompt stays off the command line');

const view = run(['prepare', file, '--block', 'show', '--bind', 'brief=[["Hello","Tanit"]]']);
checks.assert(view.status === 1 && view.json.code === 'view_only', 'a view is not an execution');

const missing = run(['run', file, '--block', 'brief', '--tanit', 'pm-lang-missing.exe'], {
  env: { PM_LANG_TANIT_URL: 'http://127.0.0.1:9' },
});
checks.assert(missing.status === 1 && missing.json && missing.json.code === 'spawn', 'a missing tanit-cli fails the run');

finish(checks);
