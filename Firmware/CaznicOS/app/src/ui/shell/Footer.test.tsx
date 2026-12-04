import { cleanup, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it } from 'vitest';
import { Footer } from './Footer';
import { TooltipProvider } from '../components';
import { initialState, useStore, type ActivityEntry } from '../../state/store';

const entry = (fields: Partial<ActivityEntry>): ActivityEntry => ({
  seq: 1,
  at: 0,
  source: 'you',
  command: 'device.arm_outputs',
  title: 'Arm outputs during preview',
  summary: '',
  plain: '',
  ok: true,
  ...fields,
});

function showLast(last: ActivityEntry) {
  useStore.setState({ activity: [last] });
  render(
    <TooltipProvider>
      <Footer version="1.0.0" />
    </TooltipProvider>,
  );
  return screen.getByRole('button', { name: /Activity/ });
}

describe('activity strip', () => {
  beforeEach(() => useStore.setState(initialState()));
  afterEach(cleanup);

  it('shows a cancelled command as cancelled, not failed, without the error colour', () => {
    const error = { code: 'cancelled', message: 'Cancelled: the outputs stay held' };
    const strip = showLast(entry({ ok: false, cancelled: true, summary: error.message, plain: error.message, error }));
    expect(strip.textContent).toContain('cancelled');
    expect(strip.textContent).not.toContain('failed');
    expect(strip.querySelector('[data-ok]')).toBeNull();
  });

  it('shows a failure as failed', () => {
    const error = { code: 'busy', message: 'Another app controls this device.' };
    const strip = showLast(entry({ ok: false, summary: error.message, plain: error.message, error }));
    expect(strip.textContent).toContain('failed');
    expect(strip.querySelector('[data-ok="false"]')).not.toBeNull();
  });
});
