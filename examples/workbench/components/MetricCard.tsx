export interface MetricCardProps {
  label: string;
  value: string;
  hint?: string;
  accent?: boolean;
}

export const MetricCard = memo((props: MetricCardProps) => (
  <Col cls="flex-1 min-w-0 bg-elevated border border-subtle rounded-md p-3 gap-1">
    <Text cls="text-2xs font-mono text-muted tracking-wide">{props.label}</Text>
    <Text cls={props.accent ? 'text-xl font-semibold tabular-nums text-accent' : 'text-xl font-semibold tabular-nums text-primary'}>
      {props.value}
    </Text>
    {props.hint ? <Text cls="text-xs text-muted truncate">{props.hint}</Text> : null}
  </Col>
));
