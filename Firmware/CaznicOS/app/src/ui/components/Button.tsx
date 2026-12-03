import { forwardRef, type ButtonHTMLAttributes, type ReactNode } from 'react';
import s from './controls.module.css';
import { cx } from '../cx';
import { Tooltip } from './Tooltip';

export type ButtonVariant = 'default' | 'primary' | 'quiet' | 'danger';

export interface ButtonProps extends ButtonHTMLAttributes<HTMLButtonElement> {
  /** primary = accent fill, at most one per view. */
  variant?: ButtonVariant;
  size?: 'm' | 's';
  /** Uppercase mono label (header actions). */
  mono?: boolean;
}

/** Text button. Labels are verbs. */
export const Button = forwardRef<HTMLButtonElement, ButtonProps>(function Button(
  { variant = 'default', size = 'm', mono, className, type = 'button', ...rest },
  ref,
) {
  return (
    <button
      ref={ref}
      type={type}
      className={cx(s.button, variant !== 'default' && s[variant], size === 's' && s.small, mono && s.mono, className)}
      {...rest}
    />
  );
});

export interface IconButtonProps extends Omit<ButtonProps, 'children'> {
  /** Accessible name, also shown as tooltip. */
  label: string;
  icon: ReactNode;
  /** Keyboard shortcut shown in the tooltip, e.g. "⌘Z". */
  shortcut?: string;
}

/** Square icon button with a tooltip. Only where an icon reads faster than a word. */
export const IconButton = forwardRef<HTMLButtonElement, IconButtonProps>(function IconButton(
  { label, icon, shortcut, variant = 'quiet', className, ...rest },
  ref,
) {
  return (
    <Tooltip content={shortcut ? `${label}  ${shortcut}` : label}>
      <Button ref={ref} variant={variant} aria-label={label} className={cx(s.icon, className)} {...rest}>
        {icon}
      </Button>
    </Tooltip>
  );
});
