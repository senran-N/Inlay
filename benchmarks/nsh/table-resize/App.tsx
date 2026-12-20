import { mount, signal, Text, View } from "nsh";
import { Window } from "nsh/desktop";
import { Button, createRichEditor, RichEditor, StarterKit, TableKit } from "nsh/base";
// Same 2-column x 11-row table for the paired native column resize drag.
const rows = Array.from({ length: 10 }, (_, i) => `| K${i} | V${i} |`).join("\n");
const content = "| Key | Value |\n| --- | --- |\n" + rows + "\n";
function App() {
  const editor = createRichEditor({
    extensions: [StarterKit, TableKit.configure({ table: { fullWidth: true } })],
    content, format: "markdown",
  });
  const info = signal("init");
  function read() {
    const json = JSON.stringify(editor.getJSON());
    info.set(json.includes("colwidth") ? "resized" : "plain");
  }
  return <View style={{ flex: 1 }}>
    <Button testID="read" onPress={read}>Read</Button>
    <Text testID="info">{info()}</Text>
    <RichEditor editor={editor} testID="perf-editor" style={{ height: 360 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);
