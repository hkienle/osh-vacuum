import { render, screen } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { HostedWifiNotice } from './HostedWifiNotice';
import { OSH_VACUUM_GITHUB_REPO } from '@/types/deviceTransport';

describe('HostedWifiNotice', () => {
  it('links to the GitHub repo and mentions self-hosted WiFi', () => {
    render(<HostedWifiNotice />);

    const link = screen.getByRole('link', { name: /github repository/i });
    expect(link).toHaveAttribute('href', OSH_VACUUM_GITHUB_REPO);
    expect(screen.getByText(/bluetooth only/i)).toBeInTheDocument();
    expect(screen.getByText(/self-hosted/i)).toBeInTheDocument();
  });
});
