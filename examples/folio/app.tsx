import { Sidebar, DataTable, Details, EmptyState, CommandPanel, Notice } from './ui/Library';
import { Print } from './Print';

const library = [
  ['暮色落在湖面之前', '林野', '自然', '8', '湖面安静下来，船影划过最后一道金光。我们把表收进背包，沿着水线，慢慢走完了这一天。', '岸边有一小块铺着松针的空地。从这里望去，远山像一层层晾在风里的纸，颜色每隔几分钟就淡一些。'],
  ['一座城的清晨', '许舟', '城市', '5', '五点四十分，第一班渡船靠岸。巷子里的豆浆店开了门，蒸汽从檐下漫到街角。', '我在河边找了一处长椅。每天最早穿过老桥的，是给花市送货的人。'],
  ['在留白处呼吸', '周棠', '设计', '12', '好的留白有自己的节奏。它让眼睛停下来，也让下一句话有了出现的理由。', '排一本书时，我会先把字都换成灰块，远远地看一眼。那些看似空着的地方，串起了一整页的声音。'],
  ['穿过杉木林的小径', '何青', '自然', '6', '一场短雨刚过，杉木林里只剩下零星的水声。', '小路顺着缓坡转了一个弯，露出溪谷和远处一座没有名字的山。我们在那里停了一会儿。'],
  ['沿海公路的最后一站', '陈岸', '旅行', '15', '公路尽头是灯塔和一家只在夏天营业的邮局。我在窗台上写完了一张明信片。', '等收信的人看到它时，海边大概已经入秋。'],
  ['声音的地图', '许舟', '城市', '9', '如果只用耳朵，我们会怎样画一张地图？我带着录音机，在两条街之间来回走了七次。', '路口有人修伞，收音机里放着旧歌。每到整点，钟声就把远近不同的街道连在一起。'],
  ['慢一点的手工书', '周棠', '设计', '7', '纸张、棉线、骨刀，三样东西就能做一本小书。先试试把一张纸对折，留意折痕的方向。', '我喜欢看书页在手里一张一张厚起来。装订完成的那一刻，也是它开始被翻阅的时刻。'],
  ['雨季的植物笔记', '林野', '自然', '4', '窗台上的蕨类在雨季长出一片新叶。它慢慢松开卷曲的叶尖，像展开一封信。', '我决定每天画一张小像，把这次舒展的过程记录下来。']
].map(([name, author, topic, time, lead, body], index) => ({
  id: 'p' + index, index, name, author, topic, minutes: Number(time), lead, body
}));
const storage = 'folio.library';
type Marks = { read: string[]; stars: string[] };
function load(): Marks {
  try {
    const data = JSON.parse(localStorage.getItem(storage) || 'null');
    if (data && Array.isArray(data.read) && Array.isArray(data.stars)) {
      const known = library.map(a => a.id);
      return { read: known.filter(id => data.read.includes(id)), stars: known.filter(id => data.stars.includes(id)) };
    }
  } catch { /* Discard unreadable bookmarks. */ }
  return { read: ['p2', 'p6'], stars: ['p0', 'p3', 'p5'] };
}

export function render() {
  const [marks, setMarks] = useState(load);
  const [section, setSection] = useState('all');
  const [query, setQuery] = useState('');
  const [selected, setSelected] = useState(library[0].id);
  const [opened, setOpened] = useState(false);
  const [shortFirst, setShort] = useState(false);
  const [palette, setPalette] = useState(false);
  const [search, setSearch] = useState('');
  const [index, setIndex] = useState(0);
  const [notice, notify] = useState({ title: '', open: false, before: marks, serial: 0 });
  const sections = [
    { id: 'all', label: '全部文章', icon: 'layers', count: library.length },
    { id: 'later', label: '待读', icon: 'inbox', count: library.length - marks.read.length },
    { id: 'star', label: '收藏', icon: 'star', count: marks.stars.length },
    { id: 'read', label: '已读', icon: 'check-circle', count: marks.read.length }
  ];
  const visible = library.filter(a => (section === 'all' || (section === 'star' ? marks.stars.includes(a.id) :
    marks.read.includes(a.id) === (section === 'read'))) && (a.name + a.author + a.topic).includes(query.trim()));
  if (shortFirst) visible.sort((a, b) => a.minutes - b.minutes);
  const current = visible.find(a => a.id === selected) || visible[0];
  const read = !!current && marks.read.includes(current.id);
  const starred = !!current && marks.stars.includes(current.id);
  const persist = (next: Marks) => { localStorage.setItem(storage, JSON.stringify(next)); setMarks(next); };
  const change = (group: 'stars' | 'read') => {
    if (!current) return;
    const old = marks[group];
    const remove = old.includes(current.id);
    persist({ ...marks, [group]: remove ? old.filter(id => id !== current.id) : [...old, current.id] });
    const title = group === 'stars' ? (remove ? '已取消收藏' : '已加入收藏') : (remove ? '已移回待读' : '已标为已读');
    notify({ title, open: true, before: marks, serial: notice.serial + 1 });
  };
  const closeNotice = () => notify({ ...notice, open: false });
  const pick = (id: string) => { setSelected(id); setOpened(true); };
  const navigate = (id: string) => { setSection(id); setOpened(false); setQuery(''); setSelected(''); };
  const showCommands = () => { setIndex(0); setSearch(''); setPalette(true); };
  const back = () => { setOpened(false); if (current) focusElement('record-' + current.id); };
  useEffect(() => { if (palette) focusElement('command-query'); }, [palette]);
  useEffect(() => { if (opened && current) scrollTo('detail-scroll', 0, 0); }, [opened, current?.id]);
  const commands = [
    ...sections.map(s => ({ id: s.id, label: '查看' + s.label, icon: s.icon, run: () => navigate(s.id) })),
    { id: 'order', label: shortFirst ? '按收录时间排序' : '按阅读时长排序', icon: 'clock', run: () => setShort(!shortFirst) },
    ...library.map(a => ({ id: a.id, label: a.name, icon: 'file-text', run: () => { navigate('all'); pick(a.id); } }))
  ];
  return <Row cls="w-full h-full bg-surface" globalKeys onKeyDown={e => {
    if ((e.ctrl || e.meta) && e.key.toLowerCase() === 'k' && !e.repeat) showCommands();
    if (!palette && e.key === 'Escape' && opened) back();
  }}>
    <Sidebar brand="拾页" sections={sections} active={section} choose={navigate} footer={
      <Col cls="w-full gap-2 px-2 pb-3">
        <Text cls="type-label text-secondary">阅读进度</Text>
        <Text cls="type-metric text-fg">{Math.round(100 * marks.read.length / library.length) + '%'}</Text>
        <Row cls="w-full gap-1">{library.map((a, i) => <Box key={a.id} cls={i < marks.read.length ?
          'h-1 flex-1 rounded-full bg-accent' : 'h-1 flex-1 rounded-full bg-subtle'} />)}</Row>
        <Text cls="type-caption text-secondary">{`已读 ${marks.read.length} / ${library.length} 篇`}</Text>
      </Col>
    } />
    <Col cls={opened && current ? 'hidden lg:flex flex-1 min-w-0 h-full px-6 pt-6 gap-4' : 'flex-1 min-w-0 h-full px-4 md:px-6 pt-6 gap-4'}>
      <Row cls="w-full items-center gap-2">
        <Col cls="flex-1 min-w-0 gap-1">
          <Text cls="type-title text-fg">{sections.find(s => s.id === section)?.label}</Text>
          <Text cls="type-caption text-secondary">{`${visible.length} 篇  ·  ${visible.reduce((n, a) => n + a.minutes, 0)} 分钟`}</Text>
        </Col>
        <Button id="launcher" variant="ghost" icon="command" tooltip="快速操作 (Ctrl+K)" ariaLabel="快速操作" onClick={showCommands}>Ctrl K</Button>
      </Row>
      <Box cls="w-full md:hidden"><Tabs id="sections" cls="w-full" items={sections.map(s => s.label)}
        active={sections.findIndex(s => s.id === section)} onChange={(i: number) => navigate(sections[i].id)} /></Box>
      <Input id="filter" ariaLabel="搜索文章" cls="w-full" leadingIcon="search" value={query}
        placeholder="搜索标题、作者或主题" onChange={v => { setQuery(v); setOpened(false); }} />
      <Col id="collection" revealKey={section} cls="w-full flex-1 min-h-0">
        {current ? <DataTable headings={['文章', '主题']} selected={current.id} choose={pick}
          order={shortFirst ? '最短优先' : '最近收录'} sort={() => setShort(!shortFirst)} rows={visible.map(a => ({
            id: a.id, name: a.name, meta: a.author + '  ·  ' + a.minutes + ' 分钟', column: a.topic,
            mark: <Print index={a.index} small />, status: marks.read.includes(a.id) ? <Badge variant="success">已读</Badge> :
              marks.stars.includes(a.id) ? <Badge variant="warning">收藏</Badge> : <Badge>待读</Badge>
          }))} /> : <EmptyState title="没有找到文章" detail="换个关键词，或返回全部文章。" label="查看全部" reset={() => navigate('all')} />}
      </Col>
    </Col>
    {current && <Details opened={opened} revision={current.id} back={back} backLabel="返回" header={
      <Row cls="flex-1 min-w-0 items-center justify-between">
        <Text cls="type-label text-secondary">阅读预览</Text>
        <Text cls="type-code text-secondary">{`0${current.index + 1} / 0${library.length}`}</Text>
      </Row>} actions={
        <Row cls="w-full gap-3">
          <Button id="star" icon="star" variant="default" onClick={() => change('stars')}>{starred ? '取消收藏' : '收藏'}</Button>
          <Button id="mark" icon={read ? 'undo' : 'check'} cls="flex-1 min-w-0" variant="primary" onClick={() => change('read')}>{read ? '移回待读' : '标为已读'}</Button>
        </Row>}>
        <Print index={current.index} />
        <Col cls="w-full gap-2">
          <Text cls="type-title text-fg">{current.name}</Text>
          <Text cls="type-label text-secondary">{`${current.author}    /    ${current.topic}    /    ${current.minutes} 分钟`}</Text>
        </Col>
        <Text cls="type-body text-fg" lineHeight={26}>{current.lead}</Text>
        <Text cls="type-body text-secondary" lineHeight={26}>{current.body}</Text>
      </Details>}
    <Notice serial={notice.serial} open={notice.open} title={notice.title} close={closeNotice} undo={() => { persist(notice.before); closeNotice(); }} />
    <CommandPanel open={palette} commands={commands} query={search} search={v => { setSearch(v); setIndex(0); }}
      index={index} highlight={setIndex} close={() => setPalette(false)} />
  </Row>;
}
