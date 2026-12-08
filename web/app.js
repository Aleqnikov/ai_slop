const byId = id => document.getElementById(id);
const source = byId('source');
const sample = byId('sample');
const highlight = byId('highlight');
const gutter = byId('gutter');
const summary = byId('summary');
const details = byId('details');
const output = byId('output');
const runButton = byId('run');
const downloadReport = byId('download-report');
const storageKey = 'vfy-studio-draft';

const outcomes = {
    PROVED: ['proved', '✓', 'Доказано', 'Все условия корректности доказаны.'],
    FAILED: ['failed', '×', 'Опровергнуто', 'Найден контрпример.'],
    UNKNOWN: ['unknown', '?', 'Неизвестно', 'Решатель не смог доказать часть условий.']
};
const badgeStyle = { UNSAT: 'unsat', SAT: 'sat', UNKNOWN: 'unknown' };
const kindLabels = {
    Main: 'Контракт функции',
    LoopPreservation: 'Сохранение инварианта',
    LoopExit: 'Выход из цикла',
    LoopConditionSafety: 'Безопасность условия цикла',
    PreconditionSafety: 'Безопасность предусловия'
};
const keywordPattern = /\/\/.*|\b(function|requires|ensures|var|return|if|else|while|invariant|assert|assume|forall|true|false|result|div)\b|\b(int|rat|poly|abs|num|den|size|coeff|set_coeff|zero_poly)\b|\b[0-9]+\b/g;

let worker;
let activeRun;
let nextRun = 0;
let loadingSample;
let fileName = 'gcd.vfy';
let report;
let markedLine;

function element(tag, className, value) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (value !== undefined) node.textContent = value;
    return node;
}

function showSummary(tone, symbol, title, description) {
    const text = element('div');
    text.append(element('h2', '', title), element('p', '', description));
    const icon = element('span', 'summary-icon', symbol);
    icon.setAttribute('aria-hidden', 'true');
    summary.className = 'summary ' + tone;
    summary.replaceChildren(icon, text);
}

function syncScroll() {
    highlight.scrollTop = source.scrollTop;
    highlight.scrollLeft = source.scrollLeft;
    gutter.scrollTop = source.scrollTop;
}

function drawCode() {
    const lines = source.value.split('\n');
    const fragment = document.createDocumentFragment();
    for (const [index, text] of lines.entries()) {
        const row = element('span', index + 1 === markedLine ? 'code-line marked' : 'code-line');
        let offset = 0;
        for (const match of text.matchAll(keywordPattern)) {
            row.append(text.slice(offset, match.index));
            let tokenClass = 'code-number';
            if (match[0].startsWith('//')) tokenClass = 'code-comment';
            else if (match[1]) tokenClass = 'code-keyword';
            else if (match[2]) tokenClass = 'code-type';
            row.append(element('span', tokenClass, match[0]));
            offset = match.index + match[0].length;
        }
        row.append(text.slice(offset) || '\u200b');
        fragment.append(row);
    }
    highlight.replaceChildren(fragment);
    gutter.textContent = lines.map((_, i) => i + 1).join('\n') + '\n';
    syncScroll();
}

function locateCursor() {
    const prefix = source.value.slice(0, source.selectionStart);
    const line = prefix.split('\n').length;
    const column = prefix.length - prefix.lastIndexOf('\n');
    byId('cursor').textContent = 'Стр ' + line + ', стлб ' + column;
}

function goToLine(line, column = 1) {
    const lines = source.value.split('\n');
    if (line < 1 || line > lines.length) return;
    let offset = 0;
    for (let i = 0; i < line - 1; i++) offset += lines[i].length + 1;
    const point = offset + Math.min(Math.max(0, column - 1), lines[line - 1].length);
    source.focus({ preventScroll: true });
    source.setSelectionRange(point, point);
    const height = parseFloat(getComputedStyle(source).lineHeight);
    source.scrollTop = Math.max(0, (line - 3) * height);
    markedLine = line;
    drawCode();
    locateCursor();
    source.closest('.editor-panel').scrollIntoView({ block: 'nearest' });
}

function setTab(tab, focus = false) {
    const results = tab === 'results';
    const tabs = [byId('results-tab'), byId('log-tab')];
    for (const [index, button] of tabs.entries()) {
        const selected = index === Number(!results);
        button.setAttribute('aria-selected', String(selected));
        button.tabIndex = selected ? 0 : -1;
        if (selected && focus) button.focus();
    }
    byId('results-view').hidden = !results;
    byId('log-view').hidden = results;
}

function saveDraft() {
    try {
        localStorage.setItem(storageKey, JSON.stringify({
            text: source.value, sample: sample.value, filename: fileName
        }));
    } catch {
        // Редактор остаётся доступен, если хранилище отключено.
    }
}

function readDraft() {
    try {
        const draft = JSON.parse(localStorage.getItem(storageKey));
        if (typeof draft?.text === 'string' && typeof draft.filename === 'string') return draft;
    } catch {
        // Повреждённую запись можно заменить новым черновиком.
    }
    return null;
}

function setFile(text, name) {
    fileName = name;
    byId('filename').textContent = name;
    source.value = text;
    source.setSelectionRange(0, 0);
    source.scrollTo(0, 0);
    markedLine = undefined;
    drawCode();
    locateCursor();
    saveDraft();
}

function clearResult() {
    report = undefined;
    downloadReport.hidden = true;
    details.replaceChildren();
    output.textContent = 'Здесь появится вывод верификатора.';
}

function setRunning(running) {
    runButton.classList.toggle('running', running);
    byId('run-label').textContent = running ? 'Остановить' : 'Проверить';
    byId('shortcut').hidden = running;
}

function stopWorker() {
    if (activeRun) clearTimeout(activeRun.timer);
    activeRun = undefined;
    worker?.terminate();
    worker = undefined;
    setRunning(false);
}

function cancelRun() {
    stopWorker();
    clearResult();
    showSummary('neutral', '·', 'Проверка остановлена', 'Можно изменить код и запустить проверку снова.');
}

function showError(error) {
    showSummary('failed', '!', error.stage || 'Ошибка', error.message);
    output.textContent = [error.stage, error.message].filter(Boolean).join('\n');
    if (error.line > 0) {
        const jump = element('button', 'button button-outline', 'Перейти к строке ' + error.line);
        jump.type = 'button';
        jump.addEventListener('click', () => goToLine(error.line, error.column));
        details.append(element('h3', 'section-heading', 'Позиция в исходном коде'), jump);
        markedLine = error.line;
        drawCode();
    }
}

function conditionRow(condition) {
    const item = element('li');
    const button = element('button', 'condition');
    button.type = 'button';
    button.addEventListener('click', () => goToLine(condition.line, condition.column));
    const label = element('span');
    label.append(element('span', 'condition-name', kindLabels[condition.kind] || condition.kind));
    const metadata = ['VC #' + condition.id, 'строка ' + condition.line];
    if (condition.crossCheck) metadata.push('PicoSAT: ' + condition.crossCheck);
    if (condition.reason) metadata.push(condition.reason);
    label.append(element('span', 'condition-meta', metadata.join(' · ')));
    const badge = element('span', 'status-label tone-' + badgeStyle[condition.status], condition.status);
    button.append(label, badge);
    item.append(button);
    return item;
}

function modelCard(condition) {
    const card = element('section', 'model');
    card.append(element('h4', '', 'VC #' + condition.id + ' · строка ' + condition.line));
    const model = element('dl');
    for (const value of condition.values || []) {
        const row = element('div', 'model-row');
        const term = element('dt', '', value.name);
        term.title = value.type;
        row.append(term, element('dd', '', value.value));
        model.append(row);
    }
    if (model.childElementCount) card.append(model);
    if ((condition.values || []).some(value => value.completed)) {
        card.append(element('p', '', 'Часть полей дополнена моделью Z3.'));
    }
    if (condition.unavailable?.length) {
        card.append(element('p', '', 'Без значения: ' + condition.unavailable.join(', ')));
    }
    if (!model.childElementCount && !condition.unavailable?.length) {
        card.append(element('p', '', 'У условия нет свободных переменных.'));
    }
    return card;
}

function formatDuration(ms) {
    return ms < 1000 ? Math.round(ms) + ' мс' : (ms / 1000).toFixed(1) + ' с';
}

function showResult({ result, verificationMs, initializationMs }) {
    clearResult();
    if (result.error) {
        showError(result.error);
        return;
    }

    const [tone, icon, title, description] = outcomes[result.verdict];
    const summary = [description, 'Проверка ' + formatDuration(verificationMs)];
    if (initializationMs !== undefined) {
        summary.push('Загрузка WebAssembly ' + formatDuration(initializationMs));
    }
    showSummary(tone, icon, title, summary.join(' · '));
    const stats = element('div', 'stats');
    for (const [status, caption] of [['UNSAT', 'Доказано'], ['SAT', 'Опровергнуто'], ['UNKNOWN', 'Неизвестно']]) {
        const count = result.conditions.filter(condition => condition.status === status).length;
        const stat = element('div', 'stat');
        stat.append(element('strong', 'tone-' + badgeStyle[status], String(count)), element('span', '', caption));
        stats.append(stat);
    }
    const list = element('ul', 'condition-list');
    for (const condition of result.conditions) list.append(conditionRow(condition));
    details.append(stats, element('h3', 'section-heading', 'Условия корректности'), list);

    const failures = result.conditions.filter(condition => condition.status === 'SAT');
    if (failures.length) {
        details.append(element('h3', 'section-heading', 'Контрпримеры'));
        for (const failure of failures) details.append(modelCard(failure));
        markedLine = failures[0].line;
        drawCode();
    }

    output.textContent = result.output || '';
    if (result.report) {
        report = { text: result.report, name: result.reportName };
        downloadReport.hidden = false;
    }
}

function startRun() {
    if (activeRun) return;
    if (loadingSample) return;
    clearResult();
    markedLine = undefined;
    drawCode();
    setTab('results');
    const cold = !worker;
    showSummary('running', '·', cold ? 'Загрузка верификатора' : 'Проверка условий', 'Выполняется в браузере.');
    setRunning(true);

    const id = ++nextRun;
    const timer = setTimeout(() => {
        stopWorker();
        showSummary('unknown', '?', 'Проверка прервана', 'Истекло общее время проверки.');
    }, 120_000);
    activeRun = { id, timer };
    try {
        if (!worker) {
            worker = new Worker(new URL('./worker.js', import.meta.url), { type: 'module' });
            worker.addEventListener('message', ({ data }) => {
                if (activeRun?.id !== data.id) return;
                if (data.phase === 'ready') {
                    showSummary('running', '·', 'Проверка условий', 'Z3 проверяет контракт и инварианты.');
                    return;
                }
                clearTimeout(activeRun.timer);
                activeRun = undefined;
                setRunning(false);
                showResult(data);
            });
            worker.addEventListener('error', event => {
                stopWorker();
                showError({ stage: 'Верификатор', message: event.message || 'Ошибка загрузки Web Worker.' });
            });
        }
        worker.postMessage({
            id,
            source: source.value,
            budget: Number(byId('budget').value),
            crossCheck: byId('cross-check').checked
        });
    } catch (error) {
        stopWorker();
        showError({ stage: 'Верификатор', message: String(error) });
    }
}

function stopSampleLoad() {
    loadingSample?.abort();
    loadingSample = undefined;
}

async function loadSample(autoRun = false) {
    stopSampleLoad();
    if (activeRun) stopWorker();
    clearResult();
    setTab('results');
    if (sample.value === 'custom') {
        setFile(source.value, 'editor.vfy');
        showSummary('neutral', '·', 'Готово к проверке', 'Запустите проверку, чтобы увидеть вердикт.');
        return;
    }

    const controller = new AbortController();
    loadingSample = controller;
    const path = sample.value;
    showSummary('running', '·', 'Загрузка примера', 'Читаем исходный код VFY.');
    try {
        const response = await fetch(new URL('./examples/' + path, import.meta.url), { signal: controller.signal });
        if (!response.ok) throw new Error('HTTP ' + response.status);
        const text = await response.text();
        if (controller.signal.aborted) return;
        setFile(text, path);
        loadingSample = undefined;
        showSummary('neutral', '·', 'Готово к проверке', 'Запустите проверку, чтобы увидеть вердикт.');
        if (autoRun) startRun();
    } catch (error) {
        if (controller.signal.aborted) return;
        loadingSample = undefined;
        showError({ stage: 'Загрузка примера', message: String(error) });
    }
}

function download(text, name) {
    const url = URL.createObjectURL(new Blob([text], { type: 'text/plain;charset=utf-8' }));
    const anchor = element('a');
    anchor.href = url;
    anchor.download = name;
    anchor.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
}

byId('run').addEventListener('click', () => {
    if (activeRun) cancelRun();
    else startRun();
});
sample.addEventListener('change', () => loadSample());
source.addEventListener('input', () => {
    stopSampleLoad();
    if (activeRun) stopWorker();
    sample.value = 'custom';
    markedLine = undefined;
    clearResult();
    showSummary('neutral', '·', 'Код изменён', 'Запустите проверку для новой версии.');
    drawCode();
    locateCursor();
    saveDraft();
});
source.addEventListener('scroll', syncScroll);
source.addEventListener('click', locateCursor);
source.addEventListener('keyup', locateCursor);
document.addEventListener('keydown', event => {
    if ((event.ctrlKey || event.metaKey) && event.key === 'Enter' && !activeRun) {
        event.preventDefault();
        startRun();
    }
});
byId('open-file').addEventListener('click', () => byId('file-input').click());
byId('file-input').addEventListener('change', async event => {
    const file = event.target.files[0];
    event.target.value = '';
    if (!file) return;
    try {
        const text = await file.text();
        stopSampleLoad();
        if (activeRun) stopWorker();
        sample.value = 'custom';
        setFile(text, file.name);
        clearResult();
        setTab('results');
        showSummary('neutral', '·', 'Файл открыт', 'Запустите проверку, чтобы увидеть вердикт.');
    } catch (error) {
        clearResult();
        showError({ stage: 'Открытие файла', message: String(error) });
    }
});
byId('save-source').addEventListener('click', () => download(source.value, fileName.split('/').pop()));
downloadReport.addEventListener('click', () => {
    if (report) download(report.text, report.name || 'counterexample.txt');
});
byId('results-tab').addEventListener('click', () => setTab('results'));
byId('log-tab').addEventListener('click', () => setTab('log'));
document.querySelector('.view-tabs').addEventListener('keydown', event => {
    if (event.key === 'ArrowLeft' || event.key === 'ArrowRight') {
        event.preventDefault();
        setTab(event.target.id === 'results-tab' ? 'log' : 'results', true);
    }
});
byId('settings-toggle').addEventListener('click', event => {
    const settings = byId('settings');
    settings.hidden = !settings.hidden;
    event.currentTarget.setAttribute('aria-expanded', String(!settings.hidden));
});
document.addEventListener('click', event => {
    if (event.target.closest('#settings, #settings-toggle')) return;
    byId('settings').hidden = true;
    byId('settings-toggle').setAttribute('aria-expanded', 'false');
});

const draft = readDraft();
if (draft) {
    sample.value = Array.from(sample.options).some(option => option.value === draft.sample) ? draft.sample : 'custom';
    setFile(draft.text, draft.filename);
} else {
    loadSample(true);
}
