import { renderHook, act } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { useOrificeMeasurementWizard } from './useOrificeMeasurementWizard';

describe('useOrificeMeasurementWizard', () => {
  it('walks through orifice steps and stores readings', () => {
    const { result } = renderHook(() => useOrificeMeasurementWizard());

    act(() => {
      result.current.setLabel('Lab run A');
      result.current.goNext();
    });
    expect(result.current.step).toBe(34);

    act(() => {
      result.current.setCurrentDraft({ negativePressure: '6,1', airflowMs: '0,194' });
      result.current.goNext();
    });
    expect(result.current.step).toBe(30);
    const reading = result.current.readings.find((row) => row.orificeMm === 34);
    expect(reading?.negativePressureKpa).toBe(6.1);
    expect(reading?.airflowMs).toBe(0.19);
    expect(reading?.airflowLMin).toBeCloseTo(14.6, 0);
    expect(reading?.calculatedAirflowLMin).toBeCloseTo(11.74, 1);
    expect(reading?.airwattsW).toBeCloseTo(1.49, 1);
  });
});
