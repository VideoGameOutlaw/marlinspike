import { defineConfig } from '@playwright/test';
export default defineConfig({
  testDir: 'e2e',
  timeout: 60000,
  webServer: { command: 'python3 -m http.server 8941 --bind 127.0.0.1 --directory dist', url: 'http://127.0.0.1:8941/', reuseExistingServer: false },
  use: { baseURL: 'http://127.0.0.1:8941/', launchOptions: { args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader'] } },
});
