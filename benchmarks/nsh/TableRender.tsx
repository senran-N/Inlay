import { mount, View } from "nsh";
import { Window } from "nsh/desktop";
import { createRichEditor, RichEditor, StarterKit, TableKit } from "nsh/base";
const rows = Array.from({ length: 120 }, (_, i) => `| R${i} | ${i} | alpha | beta |`).join("\n");
const content = "| Key | Value | Left | Right |\n| --- | --- | --- | --- |\n" + rows + "\n";
function App() {
  const editor = createRichEditor({ extensions: [StarterKit, TableKit], content, format: "markdown" });
  return <View style={{ flex: 1 }}><RichEditor editor={editor} testID="perf-editor" style={{ flex: 1 }} /></View>;
}
mount(() => <Window id="main">{App}</Window>);