import { mount, signal, Text, View } from "nsh";
import { Window } from "nsh/desktop";
import {
  Button, chain, createRichEditor, mergeCells, RichEditor, setCellSelection, StarterKit, TableKit,
} from "nsh/base";
// 2-column x 11-row full-width table; merge the header A+B, then drag the remaining column divider.
const rows = Array.from({ length: 10 }, (_, i) => `| K${i} | V${i} |`).join("\n");
const content = "| A | B |\n| --- | --- |\n" + rows + "\n";
function App() {
  const editor = createRichEditor({
    extensions: [StarterKit, TableKit.configure({ table: { fullWidth: true } })],
    content, format: "markdown",
  });
  const info = signal("init");
  function merge() {
    editor.run(chain([setCellSelection({ anchorCell: 2, headCell: 7 }), mergeCells()]));
    const json = JSON.stringify(editor.getJSON());
    info.set(json.includes('"colspan":2') ? "merged" : "merge-failed");
  }
  function read() {
    const json = JSON.stringify(editor.getJSON());
    info.set(json.includes('"colspan":2') && json.includes("colwidth") ? "resized" : "plain");
  }
  return <View style={{ flex: 1 }}>
    <Button testID="merge" onPress={merge}>Merge header</Button>
    <Button testID="read" onPress={read}>Read</Button>
    <Text testID="info">{info()}</Text>
    <RichEditor editor={editor} testID="perf-editor" style={{ height: 360 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);
