import { Line, LineChart, ResponsiveContainer, Tooltip, XAxis, YAxis } from 'recharts';
import {
  buildOrificeChartData,
  formatOrificeChartValue,
  formatOrificeRunLabel,
  ORIFICE_CHART_COLORS,
  ORIFICE_CHART_METRICS,
  orificeChartSeriesKey,
  type OrificeChartMetricConfig,
} from '@/lib/orificeMeasurementCharts';
import type { StoredOrificeMeasurementSession } from '@/lib/orificeMeasurementStorage';

interface OrificeMeasurementChartsProps {
  sessions: StoredOrificeMeasurementSession[];
}

export function OrificeMeasurementCharts({ sessions }: OrificeMeasurementChartsProps) {
  if (sessions.length === 0) {
    return (
      <p className="text-sm text-muted-foreground">
        Select saved runs below to compare measurements across orifice sizes.
      </p>
    );
  }

  return (
    <div className="space-y-4">
      {ORIFICE_CHART_METRICS.map((metric) => (
        <OrificeMetricChart key={metric.key} metric={metric} sessions={sessions} />
      ))}
    </div>
  );
}

function OrificeMetricChart({
  metric,
  sessions,
}: {
  metric: OrificeChartMetricConfig;
  sessions: StoredOrificeMeasurementSession[];
}) {
  const data = buildOrificeChartData(sessions, metric.key);
  const hasValues = data.some((point) =>
    sessions.some((session) => {
      const value = point[orificeChartSeriesKey(session.id, metric.key)];
      return typeof value === 'number' && Number.isFinite(value);
    }),
  );

  if (!hasValues) {
    return null;
  }

  return (
    <div className="space-y-2">
      <p className="text-xs font-medium tracking-wide text-muted-foreground uppercase">
        {metric.title}
      </p>
      <div className="h-40 w-full rounded-lg border bg-muted/20 p-2">
        <ResponsiveContainer width="100%" height="100%">
          <LineChart data={data} margin={{ top: 4, right: 8, bottom: 0, left: 0 }}>
            <XAxis
              dataKey="orifice"
              stroke="currentColor"
              className="text-muted-foreground"
              fontSize={10}
              tickFormatter={(value) => `${value}`}
            />
            <YAxis
              stroke="currentColor"
              className="text-muted-foreground"
              width={44}
              fontSize={10}
              tickFormatter={(value) => formatOrificeChartValue(Number(value), metric.decimals)}
            />
            <Tooltip
              labelFormatter={(label) => `Orifice ${label} mm`}
              formatter={(value, _name, item) => {
                const seriesKey = String(item.dataKey ?? '');
                const session = sessions.find(
                  (entry) => orificeChartSeriesKey(entry.id, metric.key) === seriesKey,
                );
                const label = session ? formatOrificeRunLabel(session) : seriesKey;
                const numeric = Number(value);
                if (!Number.isFinite(numeric)) {
                  return ['—', label];
                }
                return [`${formatOrificeChartValue(numeric, metric.decimals)} ${metric.unit}`, label];
              }}
            />
            {sessions.map((session, index) => {
              const dataKey = orificeChartSeriesKey(session.id, metric.key);
              const color = ORIFICE_CHART_COLORS[index % ORIFICE_CHART_COLORS.length];
              return (
                <Line
                  key={dataKey}
                  type="monotone"
                  dataKey={dataKey}
                  name={formatOrificeRunLabel(session)}
                  stroke={color}
                  dot={{ r: 2, fill: color }}
                  strokeWidth={2}
                  isAnimationActive={false}
                  connectNulls
                />
              );
            })}
          </LineChart>
        </ResponsiveContainer>
      </div>
    </div>
  );
}
