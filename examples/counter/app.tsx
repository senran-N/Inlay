export function render() {
  const count = useSignal(0);
  const [step, setStep] = useState(1);

  return (
    <Col cls="w-full h-full bg-canvas p-8 gap-6 items-start">
      <Row cls="items-center gap-3">
        <Text cls="text-2xl font-semibold text-fg">Counter</Text>
        <Badge variant="accent">Signals</Badge>
      </Row>
      <Text cls="text-sm text-muted">
        Signal leaf bindings patch only the changed text node with zero full-tree rerenders and zero idle JS ticks.
      </Text>
      <Row cls="items-center gap-3 p-4 rounded-lg bg-surface border border-subtle">
        <Button id="dec" variant="ghost" onClick={() => batchSignals(() => count.set(count.peek() - step))}>
          -
        </Button>
        <Text id="count" cls="text-2xl font-mono font-semibold text-fg min-w-16 text-center">
          {count.map(v => String(v))}
        </Text>
        <Button id="inc" variant="primary" onClick={() => batchSignals(() => count.set(count.peek() + step))}>
          +
        </Button>
        <Button id="reset" variant="ghost" onClick={() => batchSignals(() => count.set(0))}>
          Reset
        </Button>
      </Row>
      <Row cls="items-center gap-2">
        <Text cls="text-xs text-muted">Step:</Text>
        <Button id="step-1" variant={step === 1 ? "primary" : "ghost"} onClick={() => setStep(1)}>1</Button>
        <Button id="step-5" variant={step === 5 ? "primary" : "ghost"} onClick={() => setStep(5)}>5</Button>
        <Button id="step-10" variant={step === 10 ? "primary" : "ghost"} onClick={() => setStep(10)}>10</Button>
      </Row>
    </Col>
  );
}
