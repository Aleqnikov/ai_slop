import { deriveSum, evaluateSum } from './sum-invariant.mjs';

const byId = id => document.getElementById(id);
const form = byId('invariant-form');
const input = byId('increment');
const index = byId('sum-index');
const proofState = byId('proof-state');
const proofError = byId('proof-error');
const incrementError = byId('increment-error');
const results = byId('proof-result');
const empty = byId('proof-empty');
const submit = byId('derive');
const download = byId('download-sum');
const steps = Array.from(byId('proof-steps').children);
const verdicts = {
    PROVED: 'Доказано Z3',
    FAILED: 'Опровергнуто Z3',
    UNKNOWN: 'Доказательство не завершено'
};

let sum;
let worker;
let activeRun;
let nextRun = 0;
let downloadUrl;

function updateValue() {
    if (!sum) return;
    const n = index.value.trim();
    byId('sum-value').textContent = /^\d{1,12}$/.test(n)
        ? 'S(n) = ' + evaluateSum(sum, BigInt(n)) : 'Введите целое n ≥ 0';
}

function setProofState(text, verdict = '') {
    proofState.textContent = text;
    proofState.dataset.verdict = verdict;
}

function setProofError(message = '') {
    proofError.textContent = message;
    proofError.hidden = !message;
}

function updateSteps(conditions) {
    for (const step of steps) {
        const condition = conditions.find(item => item.kind === step.dataset.kind);
        const status = step.querySelector('.status-label');
        status.textContent = condition?.status ?? '—';
        status.className = 'status-label' + (condition ? ' tone-' + condition.status.toLowerCase() : '');
    }
}

function renderSum() {
    byId('invariant').textContent = sum.invariant;
    byId('postcondition').textContent = sum.postcondition;
    byId('derived-polynomials').textContent = `P(i) = ${sum.polynomial} · F(i) = ${sum.scaledSum} · D = ${sum.scale}`;
    byId('sum-source').textContent = sum.source;
    if (downloadUrl) URL.revokeObjectURL(downloadUrl);
    downloadUrl = URL.createObjectURL(new Blob([sum.source], { type: 'text/plain;charset=utf-8' }));
    download.href = downloadUrl;
    updateValue();
    updateSteps([]);
    setProofError();
    empty.hidden = true;
    results.hidden = false;
}

function finishRun() {
    if (activeRun) clearTimeout(activeRun.timer);
    activeRun = undefined;
    submit.disabled = false;
}

function stopWorker() {
    finishRun();
    worker?.terminate();
    worker = undefined;
}

function workerError(message) {
    stopWorker();
    setProofState('Проверка прервана', 'UNKNOWN');
    setProofError(message);
}

function verifySum() {
    submit.disabled = true;
    setProofState(worker ? 'Проверяем условия…' : 'Загружаем WebAssembly…');
    const id = ++nextRun;
    const timer = setTimeout(() => workerError('Истекло время проверки.'), 120_000);
    activeRun = { id, timer };

    try {
        if (!worker) {
            const instance = new Worker(new URL('./worker.js', import.meta.url), { type: 'module' });
            worker = instance;
            instance.addEventListener('message', ({ data }) => {
                if (activeRun?.id !== data.id) return;
                if (data.phase === 'ready') {
                    setProofState('Проверяем условия…');
                    return;
                }
                if (data.result.error) {
                    workerError(data.result.error.message);
                    return;
                }
                finishRun();
                const { verdict, conditions } = data.result;
                updateSteps(conditions);
                setProofState(verdicts[verdict], verdict);
                const reasons = conditions.map(condition => condition.reason).filter(Boolean);
                setProofError(reasons.join(' · '));
            });
            instance.addEventListener('error', event => {
                if (worker === instance && activeRun) {
                    workerError(event.message || 'Не удалось запустить WebAssembly.');
                }
            });
        }
        worker.postMessage({ id, source: sum.source, budget: 20_000_000, crossCheck: false });
    } catch (error) {
        workerError(String(error));
    }
}

function clearInput() {
    if (activeRun) stopWorker();
    sum = undefined;
    input.removeAttribute('aria-invalid');
    incrementError.hidden = true;
    results.hidden = true;
    empty.hidden = false;
}

form.addEventListener('submit', event => {
    event.preventDefault();
    if (activeRun) return;
    clearInput();
    try {
        sum = deriveSum(input.value);
    } catch (error) {
        input.setAttribute('aria-invalid', 'true');
        incrementError.textContent = error.message;
        incrementError.hidden = false;
        input.focus();
        return;
    }
    renderSum();
    verifySum();
});

input.addEventListener('input', clearInput);
index.addEventListener('input', updateValue);
for (const button of form.querySelectorAll('[data-polynomial]')) {
    button.addEventListener('click', () => {
        input.value = button.dataset.polynomial;
        clearInput();
        form.requestSubmit();
    });
}
form.requestSubmit();
