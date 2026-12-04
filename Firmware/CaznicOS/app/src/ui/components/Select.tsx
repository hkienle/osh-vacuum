import { Select as RadixSelect } from 'radix-ui';
import { ChevronDown } from 'lucide-react';
import s from './controls.module.css';
import { cx } from '../cx';

export interface SelectOption {
  value: string;
  label: string;
}

interface Props {
  value: string | undefined;
  options: readonly SelectOption[];
  onChange(value: string): void;
  size?: 'm' | 's';
  disabled?: boolean;
  placeholder?: string;
  /** Labels as written instead of uppercase (hex addresses). */
  keepCase?: boolean;
  'aria-label'?: string;
}

/** Dropdown for enums with more than four options (fewer use Segmented). */
export function Select({ value, options, onChange, size = 'm', disabled, placeholder, keepCase, ...aria }: Props) {
  return (
    <RadixSelect.Root value={value ?? ''} onValueChange={onChange} disabled={disabled}>
      <RadixSelect.Trigger className={cx(s.selectTrigger, size === 's' && s.small)} data-keep-case={keepCase || undefined} aria-label={aria['aria-label']}>
        <span className={s.selectValue}>
          <RadixSelect.Value placeholder={placeholder} />
        </span>
        <RadixSelect.Icon>
          <ChevronDown size={14} strokeWidth={1.5} />
        </RadixSelect.Icon>
      </RadixSelect.Trigger>
      <RadixSelect.Portal>
        <RadixSelect.Content className={s.selectContent} data-keep-case={keepCase || undefined} position="popper" sideOffset={4}>
          <RadixSelect.Viewport>
            {options.map((option) => (
              <RadixSelect.Item key={option.value} value={option.value} className={s.selectItem}>
                <RadixSelect.ItemText>{option.label}</RadixSelect.ItemText>
              </RadixSelect.Item>
            ))}
          </RadixSelect.Viewport>
        </RadixSelect.Content>
      </RadixSelect.Portal>
    </RadixSelect.Root>
  );
}
