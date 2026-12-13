export function render() {
  const count = useSignal(0);
  const [step, setStep] = useState(1);

  return (
    <Col cls="w-full h-full bg-surface p-5 gap-6 items-center justify-center">
      <Row cls="items-center gap-3">
        <Text cls="type-title text-fg">Counter</Text>
        <Badge variant="accent">Signals</Badge>
      </Row>
      <Text cls="text-sm text-muted">Choose a step, then add or subtract.</Text>
      <Row cls="items-center gap-3">
        <Button id="dec" ariaLabel="Subtract" tooltip={`Subtract ${step}`} size="lg" variant="secondary" onClick={() => batchSignals(() => count.set(count.peek() - step))}>
          -
        </Button>
        <Text id="count" cls="text-4xl tabular-nums font-semibold text-fg text-center">
          {count.map(v => String(v))}
        </Text>
        <Button id="inc" ariaLabel="Add" tooltip={`Add ${step}`} size="lg" variant="primary" onClick={() => batchSignals(() => count.set(count.peek() + step))}>
          +
        </Button>
      </Row>
      <Row cls="items-center gap-2">
        <Text cls="type-caption text-muted">Step:</Text>
        <Button id="step-1" variant={step === 1 ? "secondary" : "ghost"} onClick={() => setStep(1)}>1</Button>
        <Button id="step-5" variant={step === 5 ? "secondary" : "ghost"} onClick={() => setStep(5)}>5</Button>
        <Button id="step-10" variant={step === 10 ? "secondary" : "ghost"} onClick={() => setStep(10)}>10</Button>
      </Row>
      <Button id="reset" variant="ghost" cls="text-muted hover:text-fg" onClick={() => batchSignals(() => count.set(0))}>
        Reset
      </Button>
    </Col>
  );
}
