import { test, expect } from '@playwright/test';

for (const width of [375, 1024]) {
  test(`runs programs and steps through them at ${width}px`, async ({ page }) => {
    await page.setViewportSize({ width, height: 900 });
    await page.goto('/');
    await expect(page.getByRole('status')).toContainText('instructions recorded', { timeout: 30000 });
    await expect(page.getByLabel('Program output')).toHaveText('5\n');
    const slider = page.getByRole('slider', { name: 'Execution step' });
    expect(Number(await slider.getAttribute('max'))).toBeGreaterThan(20);
    await page.getByRole('button', { name: 'Next step' }).click();
    await expect(page.getByText(/step 2 of \d+/)).toBeVisible();
    await expect(page.getByRole('table', { name: 'Register file' }).getByRole('row').first()).toBeVisible();
    await slider.fill(await slider.getAttribute('max'));
    await expect(page.getByRole('img', { name: 'Hidden class transition graph' })).toBeVisible();
    await page.screenshot({ path: `test-results/step-${width}.png`, fullPage: true });

    await page.getByRole('textbox', { name: 'JavaScript source' }).fill('const xs = [3, 1, 2].sort();\nconsole.log(xs, 0.1 + 0.2, "😀".length)');
    await page.getByRole('button', { name: 'Run' }).click();
    await expect(page.getByLabel('Program output')).toHaveText('[ 1, 2, 3 ] 0.30000000000000004 2\n');

    await page.getByRole('tab', { name: 'Bytecode' }).click();
    await expect(page.getByRole('tabpanel', { name: 'Bytecode' })).toContainText('GETGLOBAL');
    await page.getByRole('tab', { name: 'Tokens' }).click();
    await expect(page.getByRole('tabpanel', { name: 'Tokens' })).toContainText('const');
    await page.getByRole('tab', { name: 'Syntax tree' }).click();
    await expect(page.getByRole('tabpanel', { name: 'Syntax tree' })).toContainText('VariableDeclaration');
    await page.getByRole('tab', { name: 'Caches' }).click();
    await expect(page.getByRole('tabpanel', { name: 'Caches' })).toContainText('hit rate');

    await page.getByRole('combobox', { name: 'Example program' }).selectOption('Exceptions');
    await expect(page.getByLabel('Program output')).toContainText('RangeError odd 3');

    const overflow = await page.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    expect(overflow).toBeLessThanOrEqual(0);
    await page.screenshot({ path: `test-results/page-${width}.png`, fullPage: true });
  });
}

test('works with fallback fonts', async ({ page }) => {
  await page.setViewportSize({ width: 375, height: 800 });
  await page.goto('/');
  await page.addStyleTag({ content: '* { font-family: Verdana, sans-serif !important; }' });
  await expect(page.getByRole('status')).toContainText('instructions recorded', { timeout: 30000 });
  const overflow = await page.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
  expect(overflow).toBeLessThanOrEqual(0);
  await page.screenshot({ path: 'test-results/page-verdana.png', fullPage: true });
});
