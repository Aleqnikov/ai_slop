import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const dist = resolve(process.argv[2] || 'build-web/dist');
const { default: createVerifier } = await import(pathToFileURL(resolve(dist, 'vfy.mjs')));
const verifier = await createVerifier({ locateFile: filename => resolve(dist, filename) });

for (const name of ['gcd', 'gcd_rational', 'derivative', 'simplify', 'quotient', 'flags']) {
    const source = await readFile(resolve(dist, 'examples', name + '.vfy'), 'utf8');
    // Проверяем сокращение дроби и с минимальным лимитом из настроек сайта.
    const budget = name === 'simplify' ? 2_000_000 : 20_000_000;
    const started = performance.now();
    const result = verifier.verify(source, budget, true);
    const elapsed = Math.round(performance.now() - started);
    assert.equal(result.verdict, 'PROVED', name + ': ' + (result.output || JSON.stringify(result.error)));
    if (name === 'flags') assert.equal(result.conditions[0].crossCheck, 'UNSAT');
    console.log(name + ': ' + result.verdict + ' (' + elapsed + ' ms)');
}

for (const name of ['gcd', 'derivative', 'simplify']) {
    const source = await readFile(resolve(dist, 'examples/broken', name + '.vfy'), 'utf8');
    const result = verifier.verify(source, 20000000, false);
    assert.equal(result.verdict, 'FAILED', name + ': ' + (result.output || JSON.stringify(result.error)));
    const failure = result.conditions.find(condition => condition.status === 'SAT');
    assert.ok(failure?.line > 0 && failure.values.length > 0, name + ': отсутствует модель SAT');
    assert.ok(result.report.includes('КОНТРПРИМЕРЫ'));
    console.log('broken/' + name + ': ' + result.verdict);
}

const invalid = verifier.verify('function', 2000000, false);
assert.equal(invalid.error.stage, 'Parser');
assert.equal(invalid.error.line, 1);
console.log('Некорректный исходник: диагностика Parser.');

const gcd = await readFile(resolve(dist, 'examples/gcd.vfy'), 'utf8');
const shortRun = verifier.verify(gcd, 1, false);
assert.ok(['PROVED', 'UNKNOWN'].includes(shortRun.verdict), JSON.stringify(shortRun.error));
console.log('Минимальный лимит: ' + shortRun.verdict);

// Редактор повторно использует тот же модуль, в том числе после исчерпания лимита.
const simplify = await readFile(resolve(dist, 'examples/simplify.vfy'), 'utf8');
const retry = verifier.verify(simplify, 2_000_000, false);
assert.equal(retry.verdict, 'PROVED', retry.output || JSON.stringify(retry.error));
assert.equal(retry.conditions.find(vc => vc.kind === 'LoopExit')?.status, 'UNSAT');
console.log('Повторная проверка simplify: ' + retry.verdict);
