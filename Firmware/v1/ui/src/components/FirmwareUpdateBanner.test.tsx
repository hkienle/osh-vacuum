import { render, screen } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { FirmwareUpdateBanner } from './FirmwareUpdateBanner';

describe('FirmwareUpdateBanner', () => {
  it('is hidden when firmware is compatible', () => {
    const { container } = render(
      <FirmwareUpdateBanner connected lastMessage={{ firmware_version: '1.1.0' }} />,
    );
    expect(container).toBeEmptyDOMElement();
  });

  it('shows update message for old firmware', () => {
    render(<FirmwareUpdateBanner connected lastMessage={{ firmware_version: '1.0.0' }} />);
    expect(screen.getByRole('alert')).toHaveTextContent(/Firmware update required/i);
    expect(screen.getByRole('alert')).toHaveTextContent(/1\.0\.0/);
    expect(screen.getByRole('link', { name: /open firmware repo/i })).toHaveAttribute(
      'href',
      'https://github.com/hkienle/osh-vacuum',
    );
  });

  it('shows update message when version is missing', () => {
    render(<FirmwareUpdateBanner connected lastMessage={{ speed: 20 }} />);
    expect(screen.getByRole('alert')).toHaveTextContent(/Could not read a firmware version/i);
  });
});
