// Peel gcovr XML (gzip or plain) into one UTF-8 text file, for environments where the
// job log is not retrievable. Test-only tooling: never shipped, never used at runtime.
const fs = require('fs'), zlib = require('zlib');
const [input, output] = process.argv.slice(2);
let text = fs.readFileSync(input);
if (text[0] === 0x1f && text[1] === 0x8b) text = zlib.gunzipSync(text);
fs.writeFileSync(output, text, 'utf8');
const s = text.toString('utf8');
console.log(`bytes=${s.length}`);
for (const key of ['lines-valid', 'lines-covered', 'branches-valid', 'branches-covered']) {
  const m = [...s.matchAll(new RegExp(`${key}="(\\d+)"`, 'g'))].map(x => x[1]).at(-1);
  process.stdout.write(`${key}=${m} `);
}
console.log();
