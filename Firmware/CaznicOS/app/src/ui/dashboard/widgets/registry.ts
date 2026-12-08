/**
 * Widget registry (PLAN §7.7): one component per widget kind. Port widgets show one output port; composite widgets
 * (chosen by a descriptor's `dashboard` block) show a whole module: a driver, or a dashboard block such as the chart.
 */
import type { ComponentType } from 'react';
import type { CompositeWidget, ModuleCard, PortWidget } from '../derive';
import type { PortWidgetProps } from './shared';
import { ValueWidget } from './value';
import { BarWidget } from './bar';
import { GaugeWidget } from './gauge';
import { ThermoWidget } from './thermo';
import { SliderWidget } from './slider';
import { DialWidget } from './dial';
import { ToggleWidget } from './toggle';
import { TouchWidget } from './touch';
import { ColorWidget } from './color';
import { SparkWidget } from './spark';
import { ImuWidget } from './imu';
import { TouchpadWidget } from './touchpad';
import { DisplayWidget } from './display';
import { ControlWidget } from './control';
import { BigValueWidget } from './bigvalue';
import { ChartWidget } from './chart';
import { PeakWidget } from './peak';

export interface CompositeProps {
  card: ModuleCard;
}

export const PORT_WIDGET_COMPONENTS: Record<PortWidget, ComponentType<PortWidgetProps>> = {
  value: ValueWidget,
  bar: BarWidget,
  gauge: GaugeWidget,
  thermo: ThermoWidget,
  slider: SliderWidget,
  dial: DialWidget,
  toggle: ToggleWidget,
  touch: TouchWidget,
  color: ColorWidget,
  spark: SparkWidget,
};

export const COMPOSITE_COMPONENTS: Record<CompositeWidget, ComponentType<CompositeProps>> = {
  imu: ImuWidget,
  touchpad: TouchpadWidget,
  display: DisplayWidget,
  control: ControlWidget,
  big_value: BigValueWidget,
  chart: ChartWidget,
  peak: PeakWidget,
};
