const notebook = [
  '### Reading the field',
  'Calculate speed from distance and time.',
  '',
  '$$v = \\frac{d}{t}$$',
  '',
  '```mermaid',
  'flowchart LR',
  '  A[Observe] --> B[Record]',
  '  B --> C[Review]',
  '```',
  '',
].join('\n');

export function render() {
  const [tab, setTab] = useState(0);
  const [email, setEmail] = useState('');
  const [count, setCount] = useState('');
  const [pins, setPins] = useState(0);
  const [refreshing, setRefreshing] = useState(false);
  const [sheet, setSheet] = useState(false);
  useBackHandler(() => {
    if (tab === 0) return false;
    setTab(0);
  });

  function refresh() {
    setRefreshing(true);
    setTimeout(() => {
      setRefreshing(false);
      haptic('success');
    }, 500);
  }

  return (
    <SafeArea edges="left right" keyboard cls="w-full h-full bg-canvas">
      <NavigationStack activeIndex={tab} onBack={() => setTab(0)} title="Fieldnotes"
        cls="w-full flex-1"
        actions={<Button variant="ghost" cls="touch-target" onClick={() => {
          action('toggleTheme');
          haptic('selection');
        }}>Theme</Button>}>
        <PullToRefresh cls="w-full h-full px-3 pt-2 pb-3 gap-3" refreshing={refreshing} onRefresh={refresh}>
          <Card cls="w-full p-4 gap-2 bg-surface border border-subtle rounded-xl" onLongPress={() => {
            haptic('medium');
            setSheet(true);
          }}>
            <Text cls="text-lg font-semibold">Today's observations</Text>
            <Text cls="text-sm text-secondary">Log measurements and review the field guide.</Text>
            <Button cls="touch-target" variant="primary" icon="plus" onClick={() => setSheet(true)}>
              New observation
            </Button>
          </Card>

          <Card cls="w-full p-4 gap-2 bg-surface border border-subtle rounded-xl">
            <Text cls="text-sm font-semibold">Sample details</Text>
            <Input cls="w-full touch-target" type="email" placeholder="Researcher email"
              capitalization="none" autocorrect={false} value={email} onChange={setEmail}/>
            <Input cls="w-full touch-target" type="number" placeholder="Sample count" value={count} onChange={setCount}/>
            <Swipeable rightLabel="Pin" onSwipeRight={() => { setPins(pins + 1); haptic('success'); }}>
              <Row cls="w-full px-3 py-2 rounded-lg bg-canvas items-center justify-between">
                <Text cls="text-sm">Swipe right to pin a sample</Text>
                <Text cls="text-sm text-muted">{pins}</Text>
              </Row>
            </Swipeable>
          </Card>

          <Card cls="w-full p-3 bg-surface border border-subtle rounded-xl">
            <Doc cls="w-full" fontSize={13} blockPadding={6} blockGap={5} autoHeight markdown={notebook}/>
          </Card>
        </PullToRefresh>

        <Col cls="w-full h-full px-3 py-2">
          <Doc cls="w-full flex-1" markdown={'# Field guide\n\n' + notebook}/>
        </Col>

        <Col cls="w-full h-full px-3 py-2">
          <Card cls="w-full p-4 gap-2 bg-surface border border-subtle rounded-xl">
            <Text cls="text-lg font-semibold">Sample map</Text>
            <Canvas cls="w-full" height={220} viewBox="0 0 320 220">
              <CanvasRect x={0} y={0} w={320} h={220} radius={14} fill="#16292D"/>
              <CanvasCircle cx={160} cy={110} r={62} fill="#224746" stroke="#64C5B6" strokeWidth={2}/>
              <CanvasRing cx={160} cy={110} r={79} thickness={4} startAngle={-90} sweepAngle={260} stroke="#F0B66A"/>
              <CanvasCircle cx={139} cy={91} r={6} fill="#EEF5DC"/>
              <CanvasCircle cx={185} cy={122} r={8} fill="#EEF5DC"/>
            </Canvas>
          </Card>
        </Col>
      </NavigationStack>

      <BottomTabBar value={tab} onChange={setTab} cls="w-full">
        <Tab value={0} icon="home">Log</Tab>
        <Tab value={1} icon="file-text" badge={2}>Guide</Tab>
        <Tab value={2} icon="layers">Map</Tab>
      </BottomTabBar>

      <Sheet open={sheet} side="bottom" onClose={() => setSheet(false)}>
        <SafeArea edges="top bottom" cls="w-full p-5 gap-3">
          <Text cls="text-lg font-semibold">New observation</Text>
          <Text cls="text-sm text-secondary">Save the current sample details to your field log.</Text>
          <Button cls="touch-target" variant="primary" onClick={() => { haptic('success'); setSheet(false); }}>Save sample</Button>
        </SafeArea>
      </Sheet>
    </SafeArea>
  );
}
