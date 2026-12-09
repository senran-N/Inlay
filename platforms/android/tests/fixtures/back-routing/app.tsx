// Each Back has one owner, in this order: nested navigation, hook, Android.
export function render() {
  const [page, setPage] = useState(1);
  const [handled, setHandled] = useState(false);
  useBackHandler(() => {
    if (handled) return false;
    setHandled(true);
    return true;
  });
  return <NavigationStack activeIndex={page} onBack={() => setPage(0)} title="Back routing"
      cls="w-full h-full">
    <Text>{handled ? "Hook handled" : "Root after navigation"}</Text>
    <Text>Child before navigation</Text>
  </NavigationStack>;
}
