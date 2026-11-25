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
`);

const prepared = run(['prepare', file, '--block', 'brief']);
checks.assert(prepared.status === 0 && prepared.json && prepared.json.ok === true, 'prepare exits 0');
if (!prepared.json) console.error(prepared.stdout, prepared.stderr, prepared.spawnError);
checks.assert(prepared.json.runnable === true && prepared.json.operation === 'ai', 'an ai block uses the text backend');
checks.assert(prepared.json.prompt === 'Hello Tanit.', 'prepare resolves the prompt before execution');
checks.assert(prepared.json.model === 'writer', 'block model overrides the page default');
checks.assert(prepared.json.stdin === true, 'the prompt is passed on stdin');
checks.assert(prepared.json.args.includes('--no-tools') && prepared.json.args.includes('--single-turn'), 'tanit-cli is a one-shot text turn');
checks.assert(prepared.json.args.includes('--model') && prepared.json.args.includes('writer'), 'the model is a tanit-cli flag');
checks.assert(!prepared.json.args.includes('Hello Tanit.'), 'the prompt is not placed on the command line');

const dry = run(['run', file, '--block', 'brief', '--dry-run', '--tanit', 'tanit-cli']);
checks.assert(dry.status === 0 && dry.json.dry_run === true && dry.json.prompt === 'Hello Tanit.', 'dry-run does not start tanit-cli');

const image = run(['prepare', file, '--block', 'cover']);
checks.assert(image.status === 0 && image.json.runnable === false && image.json.operation === 'image', 'image generation is not sent to the text backend');
const imageRun = run(['run', file, '--block', 'cover', '--tanit', 'pm-lang-missing.exe']);
checks.assert(imageRun.status === 1 && imageRun.json.code === 'host_operation', 'running an image block does not spawn tanit-cli');

const view = run(['prepare', file, '--block', 'show', '--bind', 'brief=[["Hello","Tanit"]]']);
checks.assert(view.status === 1 && view.json.code === 'view_only', 'a view is not an execution');

const missing = run(['run', file, '--block', 'brief', '--tanit', 'pm-lang-missing.exe']);
checks.assert(missing.status === 1 && missing.json && missing.json.code === 'spawn', 'a missing tanit-cli fails the run');

finish(checks);
