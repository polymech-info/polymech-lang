import { mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { spawnSync } from 'node:child_process';
import { createAssert, finish, requireExe, run } from './commons.mjs';

const lookup = spawnSync(process.platform === 'win32' ? 'where' : 'which', ['tanit-cli'], { encoding: 'utf8' });
if (lookup.status !== 0) {
  console.log('skip  tanit-cli is not on PATH');
  process.exit(0);
}

requireExe();
const checks = createAssert();
const file = join(mkdtempSync(join(tmpdir(), 'pm-lang-serve-')), 'page.md');
writeFileSync(file, `\`\`\`ai ping
Reply with exactly the single word pong.
\`\`\`
`);

const result = run(['run', file, '--block', 'ping'], { timeout: 180000 });
if (!result.json) console.error(result.stdout, result.stderr, result.spawnError);
checks.assert(result.status === 0 && result.json && result.json.ok === true, 'run exits 0 through the agent server');
checks.assert(typeof result.json?.output === 'string' && /pong/i.test(result.json.output), 'the completion text contains pong');
checks.assert(!/final_text/.test(result.json?.output || ''), 'the reply is completion text, not a CLI transcript');

finish(checks);
