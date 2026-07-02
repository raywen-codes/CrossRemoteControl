import { defineConfig } from 'vitest/config';

export default defineConfig({
  test: {
    globals: true,
    fileParallelism: false,
    testTimeout: 10000,
    include: ['tests/**/*.test.js'],
    exclude: [
      '**/node_modules/**',
      '**/.claude/**',
      '**/dist/**',
    ],
  },
});
