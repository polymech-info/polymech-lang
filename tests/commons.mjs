import { spawnSync } from 'node:child_process';
import { existsSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

export const PKG = resolve(dirname(fileURLToPath(import.meta.url)), '..');

export function exePath() {
  const fromEnv = process.env.PM_LANG_CLI;
  if (fromEnv && existsSync(fromEnv)) return resolve(fromEnv);
  const name = process.platform === 'win32' ? 'pm-lang.exe' : 'pm-lang';
  for (const dir of ['dev', 'release']) {
    const candidate = join(PKG, 'build', dir, name);
    if (existsSync(candidate)) return candidate;
  }
  return join(PKG, 'build', 'dev', name);
}

export function createAssert() {
  let passed = 0;
  let failed = 0;
  function assert(condition, label) {
    if (condition) {
      console.log(`  ok  ${label}`);
      passed++;
    } else {
      console.error(`  FAIL  ${label}`);
      failed++;
    }
  }
  return {
    assert,
    get passed() { return passed; },
    get failed() { return failed; },
  };
}

export function run(args, { cwd, timeout, env } = {}) {
  const result = spawnSync(exePath(), args, {
    cwd: cwd || PKG,
    encoding: 'utf8',
    timeout: timeout ?? 20_000,
    env: env ? { ...process.env, ...env } : process.env,
  });
  const stdout = String(result.stdout || '').trim();
  let json = null;
  try {
    json = stdout ? JSON.parse(stdout) : null;
  } catch {
    json = null;
  }
  return {
    status: result.status ?? -1,
    stdout,
    stderr: String(result.stderr || ''),
    json,
    spawnError: result.error ? String(result.error.message || result.error) : '',
  };
}

export function requireExe() {
  const exe = exePath();
  if (!existsSync(exe)) {
    console.error(`pm-lang not built (${exe}). Run: npm run build:cpp`);
    process.exit(1);
  }
  console.log(`pm-lang  ${exe}`);
}

export function finish(checks) {
  console.log(`\n${checks.passed} passed, ${checks.failed} failed`);
  process.exit(checks.failed ? 1 : 0);
}
