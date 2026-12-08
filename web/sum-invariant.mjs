const superscripts = ['⁰', '¹', '²', '³', '⁴'];

function readPolynomial(expression) {
    if (expression.length > 80) throw new Error('Формула должна содержать не больше 80 символов.');
    const text = expression.trim().replaceAll('−', '-').replace(/[·×]/g, '*')
        .replace(/[⁰¹²³]/g, symbol => '^' + superscripts.indexOf(symbol));
    const term = /\s*([+-]?)\s*(?:(?:(\d{1,6})\s*\*?\s*)?i(?:\s*\^\s*([0-3]))?|(\d{1,6}))\s*/y;
    const coefficients = [0n, 0n, 0n, 0n];
    let offset = 0;
    do {
        const match = term.exec(text);
        if (!match || (offset > 0 && !match[1])) {
            throw new Error('Введите сумму одночленов до i³ с целыми коэффициентами. Например, 3i + 2.');
        }
        const [, sign, multiplier, power, constant] = match;
        const degree = constant === undefined ? Number(power ?? 1) : 0;
        const value = BigInt(constant ?? multiplier ?? 1);
        coefficients[degree] += sign === '-' ? -value : value;
        offset = term.lastIndex;
    } while (offset < text.length);
    while (coefficients.length > 1 && coefficients.at(-1) === 0n) coefficients.pop();
    return coefficients;
}

function gcd(a, b) {
    while (b !== 0n) [a, b] = [b, a % b];
    return a < 0n ? -a : a;
}

function choose(n, k) {
    let result = 1n;
    for (let j = 1; j <= k; ++j) result = result * BigInt(n - j + 1) / BigInt(j);
    return result;
}

function sumPolynomial(increment) {
    // Ищем F(i) − F(i − 1) = D·P(i) с F(0) = 0. Разность i^k и
    // (i − 1)^k начинается с k·i^(k−1), поэтому коэффициенты F можно
    // вычислить сверху вниз. Факториал D даёт целые коэффициенты.
    let scale = 1n;
    for (let k = 2; k <= increment.length; ++k) scale *= BigInt(k);
    const remainder = increment.map(coefficient => coefficient * scale);
    const coefficients = Array(increment.length + 1).fill(0n);
    for (let k = increment.length; k > 0; --k) {
        const coefficient = remainder[k - 1] / BigInt(k);
        coefficients[k] = coefficient;
        for (let j = 0; j < k; ++j) {
            const sign = (k - j) % 2 === 1 ? 1n : -1n;
            remainder[j] -= sign * choose(k, j) * coefficient;
        }
    }
    const factor = coefficients.reduce(gcd, scale);
    return { scale: scale / factor, coefficients: coefficients.map(coefficient => coefficient / factor) };
}

function polynomialText(coefficients, variable, vfy = false) {
    let text = '';
    const separator = vfy ? ' * ' : '';
    for (let degree = coefficients.length - 1; degree >= 0; --degree) {
        const coefficient = coefficients[degree];
        if (coefficient === 0n) continue;
        const negative = coefficient < 0n;
        if (text) text += negative ? (vfy ? ' - ' : ' − ') : ' + ';
        else if (negative) text += vfy ? '-' : '−';
        const magnitude = negative ? -coefficient : coefficient;
        if (degree === 0) {
            text += magnitude;
        } else {
            if (magnitude !== 1n) text += magnitude + separator;
            text += vfy ? Array(degree).fill(variable).join(separator)
                : variable + (degree > 1 ? superscripts[degree] : '');
        }
    }
    return text || '0';
}

export function deriveSum(expression) {
    const increment = readPolynomial(expression);
    const { scale, coefficients } = sumPolynomial(increment);
    const scaled = (variable, separator) => scale === 1n ? variable : scale + separator + variable;
    const equality = (accumulator, counter, vfy = false) =>
        scaled(accumulator, vfy ? ' * ' : '') + ' = ' + polynomialText(coefficients, counter, vfy);
    // При инварианте i <= n условие i != n эквивалентно i < n. Так
    // отрицание условия даёт решателю явное равенство счётчика и n.
    const source = `function sum(n: int) -> int
requires n >= 0;
ensures ${equality('result', 'n', true)};
{
    var i: int := 0;
    var s: int := 0;
    while (i != n)
    invariant 0 <= i && i <= n && ${equality('s', 'i', true)};
    {
        i := i + 1;
        s := s + (${polynomialText(increment, 'i', true)});
    }
    return s;
}
`;
    return {
        source,
        scale,
        polynomial: polynomialText(increment, 'i'),
        scaledSum: polynomialText(coefficients, 'i'),
        invariant: equality('s', 'i'),
        postcondition: equality('S(n)', 'n'),
        coefficients
    };
}

export function evaluateSum({ scale, coefficients }, n) {
    let numerator = 0n;
    for (let degree = coefficients.length - 1; degree >= 0; --degree) {
        numerator = numerator * n + coefficients[degree];
    }
    return numerator / scale;
}
