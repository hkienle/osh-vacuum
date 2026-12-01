import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { describe, expect, it, vi } from 'vitest';
import { SetupWizardModal } from './SetupWizardModal';
import type { SettingsSchema } from '@/types/settings';

vi.mock('@/contexts/DeviceConnectionContext', () => ({
  useDeviceConnectionContext: () => ({
    lastMessage: { speed: 40 },
    sendMessage: vi.fn(),
  }),
}));

const schema: SettingsSchema = {
  entries: [
    {
      id: 1,
      key: 'mtr_type',
      title: 'Motor driver type',
      visible: true,
      enum_options: [
        { value: 0, label: 'Generic (PWM)' },
        { value: 1, label: 'Xiaomi G' },
      ],
    },
    {
      id: 2,
      key: 'btn_rev',
      title: 'Speed button direction',
      visible: true,
      enum_options: [
        { value: 0, label: 'Normal' },
        { value: 1, label: 'Swapped' },
      ],
    },
    {
      id: 3,
      key: 'led_rev',
      title: 'LED bar direction',
      visible: true,
      enum_options: [
        { value: 0, label: 'Normal' },
        { value: 1, label: 'Reversed' },
      ],
    },
    {
      id: 4,
      key: 'bat_cells',
      title: 'Battery series cells',
      visible: true,
      allowed_values: [4, 5, 6],
      def: 5,
    },
  ],
};

describe('SetupWizardModal', () => {
  it('walks through setup steps and saves on finish', async () => {
    const user = userEvent.setup();
    const onComplete = vi.fn();
    const onSkip = vi.fn();

    render(
      <SetupWizardModal
        open
        schema={schema}
        values={{ mtr_type: 0, btn_rev: 0, led_rev: 0, bat_cells: 5 }}
        onFieldChange={vi.fn()}
        onComplete={onComplete}
        onSkip={onSkip}
      />,
    );

    expect(screen.getByText('Hardware setup')).toBeInTheDocument();

    await user.click(screen.getByRole('button', { name: 'Next' }));
    expect(screen.getByRole('button', { name: 'Test Generic (PWM)' })).toBeInTheDocument();
    expect(screen.getByRole('button', { name: 'Test Xiaomi G' })).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: 'Next' }));
    expect(screen.getByText('40%')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: 'Next' }));
    expect(screen.getByText(/physical LED bar updates/i)).toBeInTheDocument();

    for (let i = 0; i < 2; i += 1) {
      await user.click(screen.getByRole('button', { name: 'Next' }));
    }

    expect(screen.getByText('Save configuration')).toBeInTheDocument();
    expect(screen.getByText('5S')).toBeInTheDocument();

    await user.click(screen.getByRole('button', { name: 'Save to vacuum' }));
    expect(onComplete).toHaveBeenCalledTimes(1);
  });
});
