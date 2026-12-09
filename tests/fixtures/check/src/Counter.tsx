import labels from "./labels.json";

export function Counter() {
  const [count, setCount] = useState(0);
  return <Button variant="ghost" onClick={() => setCount(count + 1)}>{labels.count}: {count}</Button>;
}
