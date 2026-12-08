import createVerifier from './vfy.mjs';

let modulePromise;

self.addEventListener('message', async ({ data }) => {
    const { id, source, timeout, crossCheck } = data;
    const started = performance.now();

    try {
        modulePromise ??= createVerifier({
            locateFile: name => new URL(name, import.meta.url).href
        });
        const verifier = await modulePromise;
        self.postMessage({ id, phase: 'ready' });
        const result = verifier.verify(source, timeout, crossCheck);
        self.postMessage({ id, phase: 'done', result, elapsed: performance.now() - started });
    } catch (error) {
        modulePromise = undefined;
        self.postMessage({
            id,
            phase: 'done',
            result: { error: { stage: 'WebAssembly', message: String(error), line: 0, column: 0 } }
        });
    }
});
