// 内存环形缓冲区日志收集器
// 拦截 console.log/warn/error 并存储到环形缓冲区，通过 API 暴露给前端

const MAX_ENTRIES = 1000;

const entries = [];
let idCounter = 0;

function addEntry(level, args) {
    const message = args.map(a => {
        if (typeof a === 'string') return a;
        if (a instanceof Error) return a.stack || a.message;
        try { return JSON.stringify(a); } catch (e) { return String(a); }
    }).join(' ');

    const entry = {
        id: ++idCounter,
        timestamp: new Date().toISOString(),
        level,
        message,
    };

    entries.push(entry);
    // 环形缓冲区：超过上限时移除最旧的
    while (entries.length > MAX_ENTRIES) {
        entries.shift();
    }

    return entry;
}

// 拦截 console 方法
const originalConsole = {
    log: console.log.bind(console),
    info: console.info.bind(console),
    warn: console.warn.bind(console),
    error: console.error.bind(console),
};

console.log = function (...args) {
    addEntry('info', args);
    originalConsole.log(...args);
};

console.info = function (...args) {
    addEntry('info', args);
    originalConsole.info(...args);
};

console.warn = function (...args) {
    addEntry('warn', args);
    originalConsole.warn(...args);
};

console.error = function (...args) {
    addEntry('error', args);
    originalConsole.error(...args);
};

// API
function getLogs({ level, limit = 200, before } = {}) {
    let result = [...entries];

    if (level) {
        result = result.filter(e => e.level === level);
    }

    if (before) {
        result = result.filter(e => e.id < before);
    }

    // 最新的在前
    result.reverse();

    if (limit > 0) {
        result = result.slice(0, limit);
    }

    return {
        entries: result,
        total: entries.length,
        hasMore: result.length >= limit,
    };
}

function getLogStats() {
    const now = Date.now();
    const last5min = entries.filter(e => now - new Date(e.timestamp).getTime() < 5 * 60 * 1000);
    return {
        total: entries.length,
        errors: entries.filter(e => e.level === 'error').length,
        warnings: entries.filter(e => e.level === 'warn').length,
        recent5min: last5min.length,
    };
}

module.exports = { getLogs, getLogStats };
