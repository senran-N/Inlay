import { SettingsPage, Section, Field, Preference } from "./ui/Settings";
import { NotePreview } from "./NotePreview";
import en from "./locales/en.json";
import zh from "./locales/zh.json";

registerMessages("en", en);
registerMessages("zh", zh);
setFallbackLocale("en");

// Persist data, not translated labels. A locale switch keeps the current draft.
const defaults = { name: "Studio", view: 0, density: "regular", preview: true, count: false };
const pages = ["inbox", "today", "all"];
const key = "workspace.preferences";

function load(): typeof defaults {
  try {
    const raw = localStorage.getItem(key);
    if (!raw) return defaults;
    const p = JSON.parse(raw);
    if (typeof p.name === "string" && p.name.trim() && Number.isInteger(p.view) && pages[p.view] &&
        (p.density === "compact" || p.density === "regular") &&
        typeof p.preview === "boolean" && typeof p.count === "boolean") {
      return { name: p.name, view: p.view, density: p.density, preview: p.preview, count: p.count };
    }
  } catch { /* An unreadable preference should not prevent the page from opening. */ }
  return defaults;
}

export function render() {
  const [saved, setSaved] = useState(load);
  const [draft, setDraft] = useState(saved);
  const [message, setMessage] = useState("");
  const chinese = useLocale().startsWith("zh");
  const dirty = draft.name !== saved.name || draft.view !== saved.view || draft.density !== saved.density ||
    draft.preview !== saved.preview || draft.count !== saved.count;
  const error = !draft.name.trim() ? t("required") : "";
  const edit = (change: Partial<typeof defaults>) => {
    setDraft({ ...draft, ...change });
    setMessage("");
  };
  const save = () => {
    if (error || !dirty) return;
    const next = { ...draft, name: draft.name.trim() };
    try {
      localStorage.setItem(key, JSON.stringify(next));
    } catch {
      setMessage("failed");
      return;
    }
    setDraft(next);
    setSaved(next);
    setMessage("saved");
  };
  const footer = (
    <Row cls="w-full items-center gap-2">
      <Box cls="flex-1 min-w-0">
        <Text cls={message === "failed" ? "type-caption text-danger" : "type-caption text-muted"}>
          {message ? t(message) : dirty ? t("unsaved") : ""}
        </Text>
      </Box>
      <Button id="revert" variant="ghost" disabled={!dirty} onClick={() => edit(saved)}>{t("cancel")}</Button>
      <Button id="save" variant="primary" disabled={!dirty || !!error} onClick={save}>{t("save")}</Button>
    </Row>
  );
  const language = (
    <Button id="language" variant="ghost" size="sm" onClick={() => setLocale(chinese ? "en" : "zh")}>
      {chinese ? "English" : "中文"}
    </Button>
  );
  return (
    <SettingsPage title={t("title")} detail={t("detail")} action={language} footer={footer}
      preview={<NotePreview name={draft.name} page={pages[draft.view]} compact={draft.density === "compact"}
        previews={draft.preview} counts={draft.count} />}>
      <Section title={t("general")} icon="folder">
        <Field label={t("name")} error={error}>
          <Input id="name" ariaLabel={t("name")} ariaDescription={error} cls="w-full" value={draft.name}
            placeholder={t("name")} onChange={name => edit({ name })} onSubmit={save} />
        </Field>
        <Field label={t("start")} hint={t("startHint")}>
          <Select id="start" ariaLabel={t("start")} cls="w-full" items={pages.map(page => t(page))}
            value={draft.view} onChange={(view: number) => edit({ view })} />
        </Field>
      </Section>
      <Section title={t("list")} icon="layers">
        <Field label={t("spacing")}>
          <ToggleGroup id="density" cls="w-full" value={draft.density} onChange={(density: string) => edit({ density })}
            items={[{ value: "compact", label: t("compact") }, { value: "regular", label: t("regular") }]} />
        </Field>
        <Preference title={t("previews")} detail={t("previewHint")}>
          <Switch id="preview" ariaLabel={t("previews")} checked={draft.preview} onChange={preview => edit({ preview })} />
        </Preference>
        <Preference title={t("counts")} detail={t("countHint")}>
          <Checkbox id="counts" ariaLabel={t("counts")} checked={draft.count} onChange={count => edit({ count })} />
        </Preference>
      </Section>
      <Button id="reset" variant="ghost" size="sm" onClick={() => edit(defaults)}>{t("reset")}</Button>
    </SettingsPage>
  );
}
