import { render, screen, waitFor } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { LogSnippetToast } from './LogSnippetToast';

describe('LogSnippetToast', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('expands and collapses recent context on button click', async () => {
    const user = userEvent.setup();
    render(<LogSnippetToast lines={['12:00:00.000  V=14.20  motor=off']} />);

    expect(screen.queryByText(/V=14.20/)).not.toBeInTheDocument();

    await user.click(screen.getByRole('button', { name: /show recent context/i }));
    expect(screen.getByText(/V=14.20/)).toBeInTheDocument();

    await user.click(screen.getByRole('button', { name: /hide recent context/i }));
    expect(screen.queryByText(/V=14.20/)).not.toBeInTheDocument();
  });

  it('copies the notification message and console lines', async () => {
    const writeText = vi.spyOn(navigator.clipboard, 'writeText').mockResolvedValue();

    const user = userEvent.setup();
    render(
      <LogSnippetToast
        message="Motor stopped: battery undervoltage"
        lines={['12:00:00.000  V=14.20  motor=off']}
      />,
    );

    await user.click(screen.getByRole('button', { name: /copy console text/i }));

    await waitFor(() => {
      expect(writeText).toHaveBeenCalledWith(
        'Motor stopped: battery undervoltage\n\n12:00:00.000  V=14.20  motor=off',
      );
    });
    expect(screen.getByRole('button', { name: /copied/i })).toBeInTheDocument();
  });
});
