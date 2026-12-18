// Review a local theme patch. No network, file writes or timers.
const changes = [
  ['surface', '页面底色', '#F4F4F5', '#F8F8F6', 3],
  ['heading', '标题', '#30343B', '#17232B', 8],
  ['body', '正文', '#434854', '#293842', 12],
  ['secondary', '次要文字', '#90949D', '#596673', 26],
  ['caption', '图注', '#9CA3AF', '#626C79', 32],
  ['accent', '强调色', '#8272EA', '#6155C7', 20],
  ['link', '链接', '#478BE4', '#245DB8', 28],
  ['success', '成功提示', '#53B691', '#167659', 35],
  ['warning', '警告', '#EC9F3D', '#97571F', 42],
  ['error', '错误', '#F87171', '#B43848', 33],
  ['focus', '键盘焦点', '#C0BAFF', '#594BCD', 46],
  ['divider', '分隔线', '#D8DADF', '#C7CED6', 7],
] as const;
const columns = [
  {key:'name',title:'用途',width:112,fixed:true},
  {key:'token',title:'变量名',minWidth:135},
  {key:'before',title:'修改前',width:116},
  {key:'after',title:'修改后',width:116},
  {key:'delta',title:'变化量',numeric:true,width:94},
];

export function render() {
  const [range,setRange] = useState<[number,number]>([0,50]);
  const [tab,setTab] = useState(0);
  const [query,setQuery] = useState('');
  const [active,choose] = useState<string>('secondary');
  const [accepted,mark] = useState<string[]>([]);
  const [sort,setSort] = useState({column:0,descending:false});
  const shown = changes.filter(([key,name,,,delta]) => delta >= range[0] && delta <= range[1] &&
    (key.includes(query.trim().toLowerCase()) || name.includes(query.trim())));
  const current = shown.find(c=>c[0]===active) || shown[0];
  const done = !!current && accepted.includes(current[0]);
  const reset = () => {setRange([0,50]); setQuery('');};
  const patch = (next:boolean) => shown.map(([key,,before,after]) => '--'+key+': '+(next?after:before)+';').join('\n');
  return <Col cls="w-full h-full bg-surface">
    <Row cls="w-full items-center px-4 md:px-6 h-14 gap-3 border-b border-line">
      <Box cls="w-8 h-8 rounded-lg bg-wash-accent items-center justify-center"><Icon name="layers" size={19} color="ink-accent"/></Box>
      <Text cls="type-heading text-fg">校样</Text>
      <Text cls="hidden sm:flex type-detail text-muted">/　工作区　/　浅色主题</Text>
      <Box cls="flex-1 min-w-0"/>
      <Text id="progress" cls="type-detail text-secondary">{'已确认 '+accepted.length+' / '+changes.length}</Text>
    </Row>
    <Col cls="w-full flex-1 min-h-0 px-4 md:px-6 py-4 gap-3">
      <Row cls="w-full items-center gap-2">
        <Text cls="type-title text-fg">配色审阅</Text>
        <Box cls="flex-1 min-w-0"/>
        <Tabs items={['清单','代码']} value={tab} onChange={setTab}/>
      </Row>
      <Row cls="w-full items-center gap-3">
        <Input id="search" ariaLabel="筛选颜色" leadingIcon="search" cls="flex-1 min-w-0" placeholder="搜索用途或变量名" value={query} onChange={setQuery}/>
        <Button id="reset" variant="ghost" onClick={reset}>重置</Button>
      </Row>
      <Row cls="w-full items-center gap-3">
        <Text cls="type-detail text-secondary">变化量</Text>
        <Box cls="flex-1 min-w-0"><Slider range id="filter" ariaLabel="变化量" lowerLabel="最小变化量" upperLabel="最大变化量"
          min={0} max={50} step={1} showValue={false} height={32} value={range} onChange={setRange}/></Box>
        <Text id="range" cls="type-code text-fg">{range.join(' – ')}</Text>
      </Row>
      {current ? <>
        <Row cls="w-full items-center gap-3">
          <Box width={40} height={40} radius={10} bg={current[3]} borderWidth={1} borderColor="border"/>
          <Col cls="flex-1 min-w-0 gap-1">
            <Text id="current" cls="type-heading text-fg truncate">{current[1]}</Text>
            <Text cls="type-code text-secondary truncate">{current[2]+' → '+current[3]}</Text>
          </Col>
          <Button id="accept" variant={done?'ghost':'primary'} onClick={()=>mark(done?accepted.filter(k=>k!==current[0]):[...accepted,current[0]])}>{done?'撤销':'确认'}</Button>
        </Row>
        {tab===0 ? <Col cls="w-full flex-1 min-h-0">
          <Table id="palette" cls="hidden md:flex w-full flex-1 min-h-0" columns={columns}
            sortColumn={sort.column} sortDesc={sort.descending} onSort={setSort}
            rows={shown.map(c=>[c[1],c[0],c[2],c[3],c[4]])} selectedRow={shown.indexOf(current)}
            onCellClick={cell=>choose(shown[cell.row][0])}/>
          <Scroll cls="md:hidden w-full flex-1 min-h-0">
            <Col cls="w-full gap-1">{shown.map(([key,name,,color,delta])=>
              <Button key={key} id={'item-'+key} variant="ghost" ariaLabel={name}
                cls={key===current[0]?'w-full h-11 px-3 bg-wash-accent':'w-full h-11 px-3'} onClick={()=>choose(key)}>
                <Row cls="w-full items-center gap-3">
                  <Box width={21} height={21} radius={6} bg={color} borderWidth={1} borderColor="border"/>
                  <Box cls="flex-1 min-w-0"><Text cls="type-detail text-fg">{name}</Text></Box>
                  {accepted.includes(key) && <Icon name="check" size={16} color="accent"/>}
                  <Text cls="type-code text-secondary">{color}</Text>
                  <Text cls="type-code text-secondary">{String(delta).padStart(2,'0')}</Text>
                </Row>
              </Button>)}</Col>
          </Scroll>
        </Col> :
          <DiffView cls="w-full flex-1 min-h-0" mode="unified" filePath="theme.css" language="css"
            oldText={patch(false)} newText={patch(true)} revealLine={shown.indexOf(current)+1}/>}
      </> : <Col cls="w-full flex-1 min-h-0 items-center justify-center gap-3">
        <Icon name="search" size={26} color="muted"/><Text cls="type-heading text-fg">没有匹配的颜色</Text>
        <Button id="all" onClick={reset}>显示全部</Button>
      </Col>}
    </Col>
  </Col>
}
