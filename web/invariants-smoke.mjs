import assert from 'node:assert/strict';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const dist = resolve(process.argv[2] || 'build-web/dist');
const { deriveSum, evaluateSum } = await import(pathToFileURL(resolve(dist, 'sum-invariant.mjs')));
const { default: createVerifier } = await import(pathToFileURL(resolve(dist, 'vfy.mjs')));
const verifier = await createVerifier({ locateFile: filename => resolve(dist, filename) });

const cases = [
    ['3i + 2', '2s = 3i² + 7i', i => 3n * i + 2n],
    ['2i − 1', 's = i²', i => 2n * i - 1n],
    ['i^2', '6s = 2i³ + 3i² + i', i => i ** 2n],
    ['i³', '4s = i⁴ + 2i³ + i²', i => i ** 3n],
    ['-3 * i + 4 - i²', '3s = −i³ − 6i² + 7i', i => -3n * i + 4n - i ** 2n],
    ['i³ - i^3', 's = 0', () => 0n],
    ['-5', 's = −5i', () => -5n],
    ['-26 + 91i - 76i² - 3i³', '12s = −9i⁴ − 322i³ + 81i² + 82i', i => -26n + 91n * i - 76n * i ** 2n - 3n * i ** 3n],
    ['999999i³', '4s = 999999i⁴ + 1999998i³ + 999999i²', i => 999999n * i ** 3n]
];

for (const [input, expectedInvariant, step] of cases) {
    const sum = deriveSum(input);
    assert.equal(sum.invariant, expectedInvariant, input);
    let expected = 0n;
    for (let i = 0n; i <= 24n; ++i) {
        if (i > 0n) expected += step(i);
        assert.equal(evaluateSum(sum, i), expected, input + ', n=' + i);
    }
    const result = verifier.verify(sum.source, 50_000, false);
    assert.equal(result.verdict, 'PROVED', result.output || JSON.stringify(result.error));
    assert.deepEqual(result.conditions.map(({ kind, status }) => [kind, status]), [
        ['Main', 'UNSAT'], ['LoopPreservation', 'UNSAT'], ['LoopExit', 'UNSAT']
    ]);
    console.log(input + ' → ' + sum.invariant + ' · PROVED');
}

for (const input of ['', 'i^4', '3.5i', 'i i', 'i+', '1000000i', 'i * i', 'i'.repeat(81)]) {
    assert.throws(() => deriveSum(input), Error, 'должно отклоняться: ' + input);
}

const incorrect = deriveSum('3i + 2').source.replace('s := s + (3 * i + 2);', 's := s + (3 * i + 3);');
const result = verifier.verify(incorrect, 20_000_000, false);
assert.equal(result.verdict, 'FAILED', result.output || JSON.stringify(result.error));
assert.equal(result.conditions.find(condition => condition.kind === 'LoopPreservation')?.status, 'SAT');
console.log('Изменённое тело цикла · FAILED');
