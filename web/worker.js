import createVerifier from './vfy.mjs';

let modulePromise;

self.addEventListener('message', async ({ data }) => {
    const { id, source, budget, crossCheck } = data;
    const coldStart = !modulePromise;
    const loadingStarted = performance.now();

    try {
        modulePromise ??= createVerifier({
            locateFile: name => new URL(name, import.meta.url).href
        });
        const verifier = await modulePromise;
        const initializationMs = coldStart ? performance.now() - loadingStarted : undefined;
        self.postMessage({ id, phase: 'ready' });
        const verificationStarted = performance.now();
        const result = verifier.verify(source, budget, crossCheck);
        const verificationMs = performance.now() - verificationStarted;
        self.postMessage({ id, phase: 'done', result, verificationMs, initializationMs });
    } catch (error) {
        modulePromise = undefined;
        self.postMessage({
            id,
            phase: 'done',
            result: { error: { stage: 'WebAssembly', message: String(error), line: 0, column: 0 } }
        });
    }
});
