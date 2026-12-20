export type IconName = 'chevron-down'|'chevron-up'|'chevron-left'|'chevron-right'|'chevrons-up-down'|'arrow-left'|'arrow-right'|'arrow-up'|'arrow-down'|'arrow-up-right'|'external-link'|'panel-left'|'panel-right'|'layout-grid'|'sidebar'|'home'|'menu'|'search'|'plus'|'minus'|'x'|'check'|'copy'|'clipboard'|'edit'|'trash'|'refresh-cw'|'download'|'upload'|'send'|'paperclip'|'sliders-horizontal'|'filter'|'more-horizontal'|'more-vertical'|'command'|'sparkles'|'play'|'pause'|'square'|'crosshair'|'undo'|'info'|'alert-circle'|'alert-triangle'|'check-circle'|'circle-dot'|'clock'|'calendar'|'sun'|'moon'|'eye'|'eye-off'|'lock'|'unlock'|'user'|'users'|'bell'|'star'|'heart'|'folder'|'file-text'|'code'|'terminal'|'settings'|'globe'|'zap'|'layers'|'inbox'|'tag'|(string & {});
export type InlayNode = { tag: string; props: Record<string, unknown>; children: unknown[] } | string | number | boolean | null | undefined | ReadSignal<SignalText> | (() => SignalText) | InlayNode[];
export type Reactive<T> = T | ReadSignal<T> | (() => T);
export interface DynamicStylePatch {
  bg?:_S|null;background?:_S|null;color?:_S|null;borderColor?:_S|null;opacity?:_N0|null;
  width?:_SN|null;height?:_SN|null;gap?:_N0|null;padding?:_N0|null;borderWidth?:_N0|null;radius?:_N0|null;
  fontSize?:_N0|null;flexGrow?:_N0|null;flexShrink?:_N0|null;
  translateX?:_N0|null;translateY?:_N0|null;scale?:_N0|null;scaleX?:_N0|null;scaleY?:_N0|null;rotate?:_N0|null;
}
type Ev<T = unknown> = ActionName | ((v: T, state: unknown) => void);
type _S = string; type _N0 = number; type _B = boolean; type _SN = string|number; type _Side = 'top'|'bottom'|'left'|'right';
type _Al = 'left'|'right'|'top'|'bottom'|'start'|'center'|'end'|'stretch'|'baseline';
type _Jst = 'start'|'center'|'end'|'between'|'around'|'evenly'|'space-between'|'space-around'|'space-evenly';
type _Ch<T = {}> = _S|({value?:_S;label?:_S;disabled?:_B} & T);
type _IndexedChoice = _S|{label:_S;disabled?:_B};
export interface CommonProps {
  id?:_S;key?:_SN;cls?:Reactive<_S>;className?:Reactive<_S>;style?:Reactive<DynamicStylePatch|null|undefined>;
  children?:InlayNode;text?:Reactive<SignalText>;label?:Reactive<SignalText>;title?:Reactive<SignalText>;
  width?:Reactive<_SN|null|undefined>;height?:Reactive<_SN|null|undefined>;minWidth?:_N0;maxWidth?:_N0;minHeight?:_N0;maxHeight?:_N0;flexGrow?:_N0;flexShrink?:_N0;
  gap?:_N0;padding?:_N0|[_N0,_N0]|[_N0,_N0,_N0,_N0];paddingX?:_N0;paddingY?:_N0;margin?:_N0;axis?:'row'|'col'|'column'|'horizontal'|'vertical';
  justify?:_Jst;align?:_Al;alignItems?:_Al;alignSelf?:'auto'|'start'|'center'|'end'|'stretch'|'baseline';wrap?:_B;clip?:_B;clipChildren?:_B;
  position?:'relative'|'absolute'|'fixed'|'sticky'|'static'|'flow';scrollWithParent?: boolean;selectionGroup?: boolean|string|number;
  offsetX?:_N0;offsetY?:_N0;inset?:_N0;top?:_N0;right?:_N0;bottom?:_N0;left?:_N0;zIndex?:_N0;
  material?:Material;motion?:MotionRole;revealKey?:_SN;
  heroId?:_SN;animateLayout?: boolean;animateChildren?: boolean;group?:_B|_S;gridCols?:_SN;gridRows?:_SN;colSpan?:_N0;rowSpan?:_N0;
  bg?:Reactive<_S|null|undefined>;background?:Reactive<_S|null|undefined>;hoverBg?:_S;activeBg?:_S;pressBg?:_S;color?:Reactive<_S|null|undefined>;borderColor?:Reactive<_S|null|undefined>;borderWidth?:_N0;focusRingColor?:_S;
  radius?:_N0|[_N0,_N0,_N0,_N0];cornerRadius?:_N0;continuousCorners?:_B;shadow?:_S|_B;opacity?:Reactive<_N0>;
  fontSize?:_N0;fontWeight?:_SN;fontFamily?: string;bold?:_B;italic?:_B;lineHeight?:_N0;letterSpacing?:_N0;ellipsis?:_B;selectable?:_B;cursor?:_S;
  transition?:_S;scale?:_N0;rotate?:_N0;translateX?:_N0;translateY?:_N0;disabled?:Reactive<_B>;visible?:Reactive<_B>;show?:Reactive<_B>;hidden?:Reactive<_B>;stopPropagation?:_B;focusable?:_B;
  bindText?:ReadSignal<SignalText>|(()=>SignalText);bindCls?:ReadSignal<_S>|(()=>_S);bindStyle?:ReadSignal<DynamicStylePatch|null|undefined>|(()=>DynamicStylePatch|null|undefined);
  bindOpacity?:ReadSignal<_N0>|(()=>_N0);bindColor?:ReadSignal<_S|null|undefined>|(()=>_S|null|undefined);bindBg?:ReadSignal<_S|null|undefined>|(()=>_S|null|undefined);bindBorderColor?:ReadSignal<_S|null|undefined>|(()=>_S|null|undefined);
  bindDisabled?:ReadSignal<_B>|(()=>_B);bindChecked?:ReadSignal<_B>|(()=>_B);bindOpen?:ReadSignal<_B>|(()=>_B);bindVisible?:ReadSignal<_B>|(()=>_B);bindHidden?:ReadSignal<_B>|(()=>_B);
  bindWidth?:ReadSignal<_SN|null|undefined>|(()=>_SN|null|undefined);bindHeight?:ReadSignal<_SN|null|undefined>|(()=>_SN|null|undefined);
  draggable?:_B;dragKind?:_S;dragLabel?:_S;dragData?:unknown;dropAccept?:_S;globalKeys?:_B;consumeKeys?:_B;
  onClick?:ActionName|((s:unknown)=>void);onDoubleClick?:Ev<null>;onRightClick?:Ev<null>;onContextMenu?:Ev<null>;onLongPress?:Ev<null>;onHover?:Ev<_B>;onFocus?:Ev<_B>;
  onDrop?:Ev<{kindHash:_N0;label:_S;data:_S}>;onFileDrop?:Ev<{files:_S[];texts:_S[]}>;onDragHover?:Ev<_B>;
  onKeyDown?:Ev<{key:_S;keyCode:_N0;ctrl:_B;shift:_B;alt:_B;meta:_B;repeat:_B}>;onTextInput?:Ev<_S>;
  dir?:'ltr'|'rtl'|'auto';ariaLabel?: string;'aria-label'?:_S;ariaDescribedBy?:_S;'aria-describedby'?:_S;ariaDescription?:_S;'aria-description'?:_S;role?:_S;
}
// ControlSize and ButtonVariant are emitted from inlay_builtin alongside the host binding names.
export interface ButtonProps extends CommonProps { size?:ControlSize;variant?:ButtonVariant;tooltip?:_S;type?:'button'|'submit';icon?:IconName;iconId?:_N0; }
export interface ToggleProps extends CommonProps { checked?:Reactive<_B>;defaultChecked?:_B;name?:_S;required?:_B;size?:ControlSize;onColor?:_S;offColor?:_S;thumbColor?:_S;trackWidth?:_N0;trackHeight?:_N0;trackRadius?:_N0;thumbRadius?:_N0;thumbPadding?:_N0;onChange?:Ev<_B>;action?:ActionName; }
export interface CheckboxProps extends CommonProps { size?:ControlSize;checked?:Reactive<_B>;defaultChecked?:_B;indeterminate?:_B;name?:_S;required?:_B;onChange?:Ev<_B>;action?:ActionName; }
export interface ProgressProps extends CommonProps { value?:Reactive<_N0>;progress?:Reactive<_N0>;bindValue?:ReadSignal<_N0>|(()=>_N0);bindProgress?:ReadSignal<_N0>|(()=>_N0);min?:_N0;max?:_N0;trackColor?:_S;animated?:_B;indeterminate?:_B;showPercent?:_B;variant?:'bar'|'ring'|'circular';thickness?:_N0; }
export type SliderProps = CommonProps & {
  size?:ControlSize;showValue?:boolean;min?:number;max?:number;step?:number;trackColor?:string;name?:string;required?:boolean;action?:ActionName;
  fillColor?:string;hoverFillColor?:string;activeFillColor?:string;thumbColor?:string;hoverThumbColor?:string;activeThumbColor?:string;
  thumbBorderColor?:string;focusRingColor?:string;trackHeight?:number;thumbSize?:number;trackRadius?:number;thumbRadius?:number;thumbBorderWidth?:number;
} & ({range?:false;value?:Reactive<number>;bindValue?:ReadSignal<number>|(()=>number);defaultValue?:number;onChange?:Ev<number>;onChangeEnd?:Ev<number>} |
     {range:true;value:readonly [number,number];lowerLabel?:string;upperLabel?:string;onChange?:Ev<[number,number]>;onChangeEnd?:Ev<[number,number]>});
export interface TextProps extends CommonProps {}
export interface BadgeProps extends TextProps { variant?:'default'|'secondary'|'accent'|'primary'|'success'|'warning'|'warn'|'danger'|'error'|'info'|'outline';dot?:_B; }
export interface VideoProps extends CommonProps { src:_S;playing?:boolean;muted?:boolean;volume?:number;loop?:boolean;controls?:boolean;playbackRate?:number;currentTime?:number;onTimeUpdate?:Ev<_N0>;onEnded?:Ev<null>;onError?:Ev<'video-unavailable'|'audio-unavailable'>; }
export interface ImageProps extends CommonProps { paused?:boolean;src?:_S;alt?:_S;spriteId?:_N0;iconId?:_N0;secondaryColor?:_S;fit?:'contain'|'cover'|'fill'; }
export interface PopoverProps extends CommonProps { open?:_B;onClose?:Ev<_B>; }
export interface TooltipProps extends CommonProps { tip?:_S; }
export interface SplitProps extends CommonProps { ratio?:_N0;minRatio?:_N0;maxRatio?:_N0;dividerSize?:_N0;onChange?:Ev<_N0>;onRatioChange?:Ev<_N0>; }
export interface ScrollProps extends CommonProps { scrollX?:_B;scrollY?:_B; }
export interface MenuProps extends CommonProps { open?:_B;onOpenChange?:Ev<_B>;items?:(_S|{value?:_S;label?:_S;shortcut?:_S;disabled?:_B;danger?:_B;separator?:_B})[];onSelect?:Ev<{index:_N0;value:_S;label:_S}>;onClose?:Ev<_B>; }
export interface ToastProps extends Omit<CommonProps, "position"> { open?:_B;description?:_S;actionLabel?:_S;variant?:'info'|'success'|'warning'|'danger';position?:'bottom-right'|'bottom-left'|'bottom-center'|'top-right'|'top-left'|'top-center';dismissible?:_B;stackIndex?:_N0;durationMs?:_N0;onAction?:Ev<null>;onDismiss?:Ev<_B>; }
export interface AccordionProps extends CommonProps { open?:_B;defaultOpen?:_B;onToggle?:Ev<_B>; }
export interface SkeletonProps extends CommonProps { shape?:'rect'|'circle'|'text';animated?:_B;lines?:_N0; }
export interface RadioGroupProps extends CommonProps { size?:ControlSize;items?:_Ch<{description?:_S}>[];value?:_SN;defaultValue?:_SN;orientation?:'vertical'|'horizontal';name?:_S;required?:_B;onChange?:Ev<string>; }
export type ToggleGroupProps = CommonProps & { size?:ControlSize;variant?:'outline';items?:_Ch<{iconId?:_N0}>[]; } & (
  {multiple?:false;value?:_S;values?:never;onChange?:Ev<string>} |
  {multiple:true;value?:never;values?:_S[];onChange?:Ev<string[]>});
export interface DateRange { start:string;end:string|null; }
export type DatePickerProps = CommonProps & { defaultMonth?:string;min?:string;max?:string;disabledDates?:string[];firstDayOfWeek?:number; } & ({ mode?:'single';value?:string|null;defaultValue?:string;onChange?:Ev<string>; } | { mode:'range';value?:DateRange|null;defaultValue?:DateRange;onChange?:Ev<DateRange>; });
export type CalendarProps = DatePickerProps & { headless?:boolean; };
export interface TimeFieldProps extends CommonProps { value?:string;defaultValue?:string;onChange?:Ev<string>;onSubmit?:Ev<string>; }
export interface ColorPickerProps extends CommonProps { value?:_S;defaultValue?:_S;presets?:_S[];swatches?:_S[];onChange?:Ev<_S>; }
export interface HoverCardProps extends CommonProps { openDelayMs?:_N0;closeDelayMs?:_N0; }
export interface DockSpaceProps extends CommonProps { tabBarHeight?:_N0;dividerSize?:_N0;layoutJson?:_S;onActiveChange?:Ev<_S>;onLayoutChange?:Ev<_S>;onTearOff?:Ev<_S>; }
export interface DockPaneProps extends CommonProps { paneId?:_SN;closable?:_B;pinned?:_B;dirty?:_B;splitSecond?:_B;badgeColor?:_S;iconId?:_N0;onClose?:Ev<_S>; }
export interface MathProps extends CommonProps { tex?:_S;display?:_B; }
export interface DiagramProps extends CommonProps { source?:_S; }
export interface TreeItemProps extends CommonProps { label?:_S;leaf?:_B;onSelect?:Ev<{label:_S;open:_B}>; open?:_B;defaultOpen?:_B;expanded?:_B;selected?:_B;icon?:IconName;onToggle?:Ev<_B>; }
export interface IconProps extends CommonProps { name?:IconName;iconId?:_N0;path?:_S;d?:_S;viewBox?:_S|[_N0,_N0,_N0,_N0];strokeWidth?:_N0;filled?:_B;size?:_N0;secondaryColor?:_S; }
export interface SvgProps extends IconProps {}
export interface KbdProps extends CommonProps {}
export interface PresenceProps extends CommonProps { open?:_B;show?:_B;mounted?:_B;exitScale?:_N0;exitY?:_N0; }
type ChoiceChange = {items:_IndexedChoice[];onChange?:Ev<number>} |
  {items?:undefined;onChange?:Ev<string|number>};
export type TabsProps = CommonProps & ChoiceChange & { size?:ControlSize;variant?:'pill'|'underline';value?:_SN;active?:_SN;selected?:_SN; };
export interface TabProps extends CommonProps { value?:_SN;icon?:IconName;iconId?:_N0;badge?:_SN; }
export type SelectProps = CommonProps & ChoiceChange & { size?:ControlSize;value?:_SN;defaultValue?:_SN;selected?:_SN;placeholder?:_S;open?:_B;searchable?:_B;
  /** Keep the search field but let the application provide filtered results. */
  filterable?:_B;onQueryChange?:Ev<string>;loading?:_B;loadingText?:_S;emptyText?:_S;errorText?:_S;
  name?:_S;required?:_B;onOpenChange?:Ev<_B>; };
export interface OptionProps extends CommonProps { value?:_SN; }
export interface MenuItemProps extends CommonProps { value?:_S;shortcut?:_S;icon?:IconName;iconId?:_N0;checked?:_B;danger?:_B;destructive?:_B;onSelect?:Ev<{index:_N0;value:_S;label:_S}>; }
export interface TableSpanCell {
  row:number; column:number; rowSpan?:number; colSpan?:number; text?:string; header?:boolean;
}
export interface TableProps extends CommonProps {
  spanCells?:TableSpanCell[]; cellIdPrefix?:string;
  columns?:(_S|{key?:_S;title?:_S;label?:_S;width?:_N0;minWidth?:_N0;maxWidth?:_N0;align?:'left'|'center'|'right';numeric?:_B;sortable?:_B;resizable?:_B;fixed?:_B|'left'|'right'})[];rows?:unknown[];headerHeight?:_N0;rowHeight?:_N0;cellPaddingX?:_N0;selectedRow?:_N0;sortColumn?:_N0;sortCol?:_N0;sortDesc?:_B;sortDescending?:_B;stickyHeader?:_B;striped?:_B;zebra?:_B;showColumnLines?:_B;columnLines?:_B;horizontalScroll?:_B;headerBg?:_S;zebraBg?:_S;hoverRowBg?:_S;selectedRowBg?:_S;onSort?:Ev<{column:_N0;key:_S;descending:_B}>;onRowClick?:Ev<{row:_N0}>;cellRanges?:{top:number;left:number;right:number;bottom:number}[];activeRow?:number;activeColumn?:number;onCellDrag?:Ev<{fromRow:number;fromColumn:number;first:boolean;row:number;column:number;key:string;shift:boolean;additive:boolean;doubleClick:boolean}>;onCellClick?:Ev<{row:number;column:number;key:string;shift:boolean;additive:boolean;doubleClick:boolean}>; }
export interface TableRowProps extends CommonProps { selected?:_B; }
export interface TableCellProps extends CommonProps { align?:'left'|'center'|'right';numeric?:_B; }
export interface ModalProps extends CommonProps { open?:_B;headless?:_B;bare?:_B;onClose?:Ev<_B>; }
export interface AvatarProps extends CommonProps { name?:_S;initials?:_S;src?:_S;spriteId?:_N0;size?:_N0|'xs'|'sm'|'md'|'lg'|'xl'|'2xl';shape?:'circle'|'squircle'|'rounded';status?:'online'|'busy'|'away'|'offline'|'none';statusColor?:_S;ring?:_B;ringColor?:_S; }
export interface SpanProps extends CommonProps { bold?:_B;italic?:_B;underline?:_B;strikethrough?:_B;code?:_B; }
export interface LinkProps extends Omit<SpanProps, "onClick"> { href?:_S;to?:_S;replace?:_B;onClick?:Ev<_S|null>; }
export interface FormProps extends CommonProps { resetKey?:_S;onSubmit?:Ev<Record<_S,_S|_B|_N0|[number,number]>>;onInvalid?:Ev<_S[]>; }
export type InputKind = 'text'|'email'|'number'|'phone'|'tel'|'url'|'search'|'password';
export interface InputProps extends CommonProps {
  size?:ControlSize;
  bindValue?:ReadSignal<string>|(()=>string);
  type?:InputKind;inputKind?: InputKind;capitalization?:'none'|'sentences'|'words'|'letters';autocorrect?:_B;hideTouchHandles?:_B;
  name?:_S;value?:Reactive<_S>;defaultValue?:_S;placeholder?:_S;pattern?:_S;variant?:'default'|'bare'|'unstyled'|'ghost';bare?:_B;
  leadingIcon?:IconName|_N0;trailingIcon?:IconName|_N0;required?:_B;minLength?:_N0;maxLength?:_N0;error?:_S;
  password?:_B;escapeBlurs?:_B;multiline?:_B;wordWrap?:_B;autoGrow?: boolean;minHeight?:_N0;maxHeight?:_N0;readOnly?:_B;submitOnEnter?:_B;
  onReplace?:Ev<{start:number;end:number;text:string}>;
  canUndo?:boolean;canRedo?:boolean;onEditCommand?:Ev<{command:'copy'|'cut'|'paste'|'pastePlain'|'undo'|'redo'|'toggleTask';anchor:number;cursor:number}>;
  highlights?:{offset:_N0;length:_N0;bold?:boolean;italic?:boolean;underline?:boolean;strikethrough?:boolean;code?:boolean;heading?:1|2;marker?:number;object?:boolean;remoteCaret?:boolean;color?:_S;bg?:_S;borderColor?:_S;radius?:_N0;atomic?:_B}[];ghostText?:_S;ghostColor?:_S;acceptGhostOnTab?:_B;
  onAcceptGhost?:Ev<_S>;onPasteImage?:Ev<_B>;onCaret?:Ev<{cursor:_N0;anchor:_N0;x:_N0;y:_N0;w:_N0;h:_N0}>;onChange?:Ev<_S>;onSubmit?:Ev<_S>;
}
export interface SlotProps extends CommonProps { name:SlotName;props?:unknown; }
export interface PortalProps extends CommonProps {
  name:PortalName;url?:_S;html?:_S;zoom?:_N0;findQuery?:_S;findMatchCase?:_B;findForward?:_B;navAction?:_S;evalScript?:_S;initScript?:_S;postMessage?:_S;
  onStateChange?:Ev<{loading:_B;canGoBack:_B;canGoForward:_B;zoom:_N0;title:_S;url:_S;faviconUrl:_S;find:{active:_B;activeMatch:_N0;totalMatches:_N0}}>;
  onMessage?:Ev<unknown>;onNavigate?:Ev<{url:_S}>;
}
export interface DocProps extends CommonProps {
  document?:DocumentName;markdown?:_S;streamingRepair?:_B;findQuery?:_S;autoHeight?:_B;blockPadding?:_N0;blockGap?:_N0;
  onLinkClick?:Ev<{url:_S;text:_S;kind:_S}>;onSelectionChange?:Ev<{active:_B;text:_S;markdown:_S;rect:{x:_N0;y:_N0;w:_N0;h:_N0}}>;
  onFindResult?:Ev<{count:_N0;activeIndex:_N0}>;onTaskToggle?:Ev<{blockIndex:_N0;checked:_B}>;onDiagramNodeClick?:Ev<{nodeId:_S;blockIndex:_N0}>;
}
export interface TerminalProps extends CommonProps {
  buffer?:TerminalName;ansi?:_S;lines?:_S[];showChrome?:_B;cols?:_N0;rows?:_N0;cellWidth?:_N0;cursorCol?:_N0;cursorRow?:_N0;cursorColor?:_S;
  autoFit?:_B;focusable?:_B;interactiveSelection?:_B;palette?:_S[];captureInput?:_B;bracketedPaste?:_B;mouseReporting?:_B;appCursor?:_B;
  searchColor?:_S;searchActiveColor?:_S;searchMatches?:{row:_N0;startCol:_N0;endCol:_N0;active?:_B}[];
  cursorShape?:'underline'|'block'|'bar'|'beam'|'hollow';cursorVisible?:_B;
  onCellClick?:Ev<{col:_N0;row:_N0;right:_B}>;onLinkClick?:Ev<{hyperlinkId:_N0;col:_N0;row:_N0}>;onResize?:Ev<{cols:_N0;rows:_N0}>;
  onSelectionChange?:Ev<{hasSelection:_B;startCol:_N0;startRow:_N0;endCol:_N0;endRow:_N0}>;onWheel?:Ev<{deltaY:_N0}>;
  onInput?:Ev<{text:_S;keyCode:_N0;mods:_N0;repeat:_B;vt:_S}>;onPaste?:Ev<{text:_S}>;onMouse?:Ev<{button:_N0;col:_N0;row:_N0;down:_B;released:_B;moved:_B;sgr:_S}>;
}
export interface CodeEditorProps extends CommonProps {
  /** One-based inclusive document lines. Set revealLine to 0 to re-arm the same destination. */
  revealLine?:number;onVisibleRangeChange?:Ev<{startLine:number;endLine:number}>;
  buffer:BufferName;language?:_S;highlightBrackets?:_B;showIndentGuides?:_B;showDiagnosticTooltips?:_B;readOnly?:_B;wordWrap?:_B;autoHeight?:_B;
  showOverviewRuler?:_B;showMinimap?: boolean;minimap?:_B;showLineNumbers?:_B;lineNumbers?:_B;fontSize?:_N0;stickyHeader?:_S;ghostText?:_S;inlineCompletion?:_S;
  searchQuery?:_S;searchCaseSensitive?:_B;scrollX?:_N0;scrollY?:_N0;
  inlayHints?:{line:_N0;col?:_N0;colByte?:_N0;text:_S;color?:_S;bg?:_S;borderColor?:_S;radius?:_N0}[];
  inlineHighlights?:{line:_N0;startCol:_N0;endCol:_N0;bg?:_S;borderColor?:_S;radius?:_N0}[];
  overviewMarkers?:{line:_N0;color?:_S;lane?:_N0}[];lineDecorations?:{line:_N0;rowBg?:_S;gutterBar?:_S;gutterTag?:_S;gutterTagColor?:_S}[];
  folds?:{start?:_N0;end?:_N0;startLine?:_N0;endLine?:_N0;collapsed?:_B}[];viewZones?:{id:_N0;afterLine:_N0;height:_N0;aboveLine?:_B;fillColor?:_S}[];
  onScroll?:Ev<{x:_N0;y:_N0}>;onCursorChange?:Ev<{cursorByte:_N0;anchorByte:_N0;line:_N0;col:_N0;cursorCount:_N0}>;
  onCompletionAccept?:Ev<_S>;onCompletionDismiss?:Ev<_B>;onGutterClick?:Ev<{line:_N0}>;onGutterRange?:Ev<{startLine:_N0;endLine:_N0;dragging:_B}>;
}
/** One-based inclusive source lines; both bounds are zero for an empty side. */
export interface DiffVisibleRange { oldStart:number;oldEnd:number;newStart:number;newEnd:number; }
export interface DiffViewProps extends CommonProps {
  revealLine?:number;revealSide?:'old'|'new';onVisibleRangeChange?:Ev<DiffVisibleRange>;
  oldText:_S;newText:_S;language?:_S;filePath?:_S;mode?:'split'|'unified';contextLines?:_N0;collapseUnchanged?:_B;wordDiff?:_B;showOverviewRuler?:_B;showLineNumbers?:_B;editable?:_B;
  hunkActions?:{id:_S;label:_S}[];annotations?:{line:_N0;side?:'old'|'new';height?:_N0;author?:_S;body:_S;color?:_S}[];
  onGutterClick?:Ev<{line:_N0;side:_S;origLine:_N0}>;onGutterRange?:Ev<{startLine:_N0;endLine:_N0;dragging:_B;side:_S}>;
  onChange?:Ev<_S>;onHunkAction?:Ev<{hunkIndex:_N0;actionId:_S;oldStart:_N0;oldCount:_N0;newStart:_N0;newCount:_N0}>;
}
/** Model keys beyond Number.MAX_SAFE_INTEGER are emitted as exact decimal strings. */
export interface ModelSelection { index:_N0;rowId:_N0|_S;label:_S; }
export interface VirtualListProps extends CommonProps { model?:ModelName;onSelect?:Ev<{index:_N0;rowId?:_N0|_S;label?:_S}>;count?:_N0;itemHeight?:_N0;estimatedItemHeight?: number;variableHeight?: boolean;rowGap?:_N0;overscan?:_N0;stickToBottom?:_B;showScrollbar?:_B;items?:unknown[];renderItem?:(i:_N0)=>InlayNode;onRange?:Ev<{first:_N0;end:_N0}>; }
export interface TreeProps extends CommonProps { model?:ModelName;onSelect?:Ev<ModelSelection & {depth:_N0;expanded:_B}>;showIndentGuide?:_B;rowHeight?:_N0;indent?:_N0; }

type _FileDlgOpts = {defaultLocation?:_S;multiple?:_B;filters?:{name:_S;pattern:_S}[]};
type _FileDlgRes = Promise<{cancelled:_B;error:_B;selectedFilter?:_N0;paths:_S[]}>;
type _CmdDesc = {id:_SN;title?:_S;name?:_S;category?:_S;shortcut?:_S;chord?:_S;enabled?:_B;allowWhenTyping?:_B;scope?:_SN};
type _ElemRect = {x:_N0;y:_N0;w:_N0;h:_N0;visible:_B;visibleX:_N0;visibleY:_N0;visibleW:_N0;visibleH:_N0;opacity:_N0}|null;
type _ConsoleApi = {debug(...a:unknown[]):void;log(...a:unknown[]):void;info(...a:unknown[]):void;warn(...a:unknown[]):void;error(...a:unknown[]):void};
type _StorageApi = {readonly length:_N0;getItem(k:_S):_S|null;setItem(k:_S,v:_S):void;removeItem(k:_S):void;clear():void;key(i:_N0):_S|null};
export interface Context<T> {defaultValue:T;Provider:(p:{value:T;render?:(v:T)=>_N;children?:((v:T)=>_N)|_N})=>_N;}
declare function action(name:ActionName,payload?:unknown):_B;
declare function invokeNativePlugin(name:string,permission:'read'|'write'|'execute'|'admin',command:string,input?:string):string;
declare function request<T=unknown>(name:AsyncActionName,payload?:unknown):Promise<T>&{cancel():_B};
declare function fuzzyMatch(p:_S,c:_S):{matched:_B;score:_N0;positions:_N0[]};
declare function setUiZoom(z:_N0):_N0;
declare function __jsx(t:unknown,p:Record<_S,unknown>|null,...c:unknown[]):_N;
declare function __frag(p?:{children?:unknown},...c:unknown[]):_N[];
declare const state:Record<_S,any>;
declare class TextEncoder {readonly encoding:_S;encode(i?:_S):Uint8Array;encodeInto(s:_S,d:Uint8Array):{read:_N0;written:_N0};}
declare class TextDecoder {readonly encoding:_S;constructor(l?:_S);decode(i?:ArrayBuffer|ArrayBufferView):_S;}
declare class URLSearchParams implements Iterable<[_S,_S]> {readonly size:_N0;constructor(i?:_S|_S[][]|Record<_S,_S>|URLSearchParams);append(n:_S,v:_S):void;delete(n:_S):void;get(n:_S):_S|null;getAll(n:_S):_S[];has(n:_S):_B;set(n:_S,v:_S):void;sort():void;entries():IterableIterator<[_S,_S]>;keys():IterableIterator<_S>;values():IterableIterator<_S>;forEach(cb:(v:_S,k:_S,p:URLSearchParams)=>void):void;[Symbol.iterator]():IterableIterator<[_S,_S]>;toString():_S;}
declare class URL {protocol:_S;username:_S;password:_S;hostname:_S;port:_S;host:_S;readonly origin:_S;pathname:_S;search:_S;readonly searchParams:URLSearchParams;hash:_S;readonly href:_S;constructor(u:_S,b?:_S|URL);toString():_S;toJSON():_S;}
export interface AbortSignal {
  readonly aborted:_B;readonly reason:unknown;
  onabort?:((ev:{type:'abort';target:AbortSignal})=>void)|null;
  addEventListener(type:_S,fn:(ev:any)=>void):void;removeEventListener(type:_S,fn:(ev:any)=>void):void;
}
declare class AbortController {readonly signal:AbortSignal;constructor();abort(reason?:unknown):void;}
declare class Headers implements Iterable<[_S,_S]> {
  constructor(init?:Headers|[_S,_S][]|Record<_S,_S>);
  append(name:_S,value:_S):void;get(name:_S):_S|null;has(name:_S):_B;
  [Symbol.iterator]():IterableIterator<[_S,_S]>;
}
export interface ResponseBodyReader {
  read():Promise<{done:false;value:Uint8Array}|{done:true;value:undefined}>;
  cancel():Promise<void>;releaseLock():void;
}
export interface Response {
  readonly status:_N0;readonly ok:_B;readonly headers:Headers;readonly url:_S;readonly bodyUsed:_B;
  readonly body:{getReader():ResponseBodyReader;cancel():Promise<void>};
  text():Promise<_S>;json<T=any>():Promise<T>;arrayBuffer():Promise<ArrayBuffer>;
}
export interface RequestInit {
  method?:_S;headers?:Headers|[_S,_S][]|Record<_S,_S>;body?:_S|ArrayBuffer|ArrayBufferView|null;signal?:AbortSignal;
}
declare function fetch(url:_S|URL,init?:RequestInit):Promise<Response>;
declare class WebSocket {
  static readonly CONNECTING:0;static readonly OPEN:1;static readonly CLOSING:2;static readonly CLOSED:3;
  readonly url:_S;readonly readyState:_N0;binaryType:'arraybuffer';
  onopen?:((ev:{type:'open';target:WebSocket})=>void)|null;
  onmessage?:((ev:{type:'message';target:WebSocket;data:_S|ArrayBuffer})=>void)|null;
  onerror?:((ev:{type:'error';target:WebSocket;message?:_S})=>void)|null;
  onclose?:((ev:{type:'close';target:WebSocket;code:_N0;wasClean:_B})=>void)|null;
  constructor(url:_S|URL);
  addEventListener(type:_S,fn:(ev:any)=>void):void;removeEventListener(type:_S,fn:(ev:any)=>void):void;
  send(data:_S|ArrayBuffer|ArrayBufferView):void;close(code?:_N0,reason?:_S):void;
}

type _N = InlayNode; type _C = CommonProps;
declare namespace ui {
  function box(p?:_C|_N,...c:_N[]):_N;function row(p?:_C|_N,...c:_N[]):_N;function col(p?:_C|_N,...c:_N[]):_N;
  function card(p?:_C|_N,...c:_N[]):_N;function form(p?:FormProps|_N,...c:_N[]):_N;function spacer(p?:_C):_N;
  function text(p?:_S|_C,...c:_N[]):_N;function button(p?:_S|ButtonProps,...c:_N[]):_N;function input(p?:InputProps):_N;
  function toggle(p?:ToggleProps):_N;function checkbox(p?:CheckboxProps):_N;function tabs(p?:TabsProps,...c:_N[]):_N;function combobox(p?:SelectProps,...c:_N[]):_N;
  function scroll(p?:ScrollProps|_N,...c:_N[]):_N;function progress(p?:ProgressProps):_N;function slider(p?:SliderProps):_N;function badge(p?:_S|BadgeProps,...c:_N[]):_N;
  function divider(p?:_C):_N;function image(p?:ImageProps):_N;function video(p:VideoProps):_N;function modal(p?:ModalProps|_N,...c:_N[]):_N;function popover(p?:PopoverProps|_N,...c:_N[]):_N;
  function tooltip(p?:TooltipProps|_N,...c:_N[]):_N;function split(p?:SplitProps|_N,...c:_N[]):_N;function math(p?:_S|MathProps):_N;function diagram(p?:_S|DiagramProps):_N;
  function slot(p?:SlotName|SlotProps):_N;function portal(p?:PortalName|PortalProps):_N;function doc(p?:_S|DocProps):_N;
  function codeEditor(p?:BufferName|CodeEditorProps,...c:_N[]):_N;function terminal(p?:_S|TerminalProps):_N;
  function dockSpace(p?:DockSpaceProps|_N,...c:_N[]):_N;function dockPane(p?:DockPaneProps|_N,...c:_N[]):_N;function sheet(p?:SheetProps|_N,...c:_N[]):_N;
  function hoverCard(p?:HoverCardProps|_N,...c:_N[]):_N;function radioGroup(p?:RadioGroupProps):_N;function toggleGroup(p?:ToggleGroupProps):_N;
  function calendar(p?:CalendarProps,...c:_N[]):_N;function datePicker(p?:DatePickerProps,...c:_N[]):_N;function timeField(p?:TimeFieldProps):_N;function colorPicker(p?:ColorPickerProps):_N;function viewZone(p?:{zoneId:_N0},...c:_N[]):_N;
  function diffView(p?:DiffViewProps):_N;function virtualList(p?:VirtualListProps,...c:_N[]):_N;function table(p?:TableProps,...c:_N[]):_N;
  function tree(p?:TreeProps,...c:_N[]):_N;function treeItem(p?:_S|TreeItemProps,...c:_N[]):_N;function menu(p?:MenuProps,...c:_N[]):_N;
  function contextMenu(p?:MenuProps,...c:_N[]):_N;function avatar(p?:_S|AvatarProps):_N;function toast(p?:_S|ToastProps,...c:_N[]):_N;
  function accordion(p?:_S|AccordionProps,...c:_N[]):_N;function skeleton(p?:SkeletonProps):_N;function icon(p?:IconName|IconProps):_N;
  function svg(p?:_S|SvgProps):_N;function kbd(p?:_S|KbdProps):_N;function presence(p?:PresenceProps|_N,...c:_N[]):_N;
  function tab(p?:TabProps|_N,...c:_N[]):_N;function select(p?:SelectProps,...c:_N[]):_N;function selectTrigger(p?:_C|_N,...c:_N[]):_N;
  function option(p?:OptionProps,...c:_N[]):_N;function dropdownMenu(p?:MenuProps,...c:_N[]):_N;function menuItem(p?:MenuItemProps,...c:_N[]):_N;
  function menuSeparator(p?:_C):_N;function tableHeader(p?:_C,...c:_N[]):_N;function tableRow(p?:TableRowProps,...c:_N[]):_N;
  function tableCell(p?:TableCellProps,...c:_N[]):_N;function inputGroup(p?:_C|_N,...c:_N[]):_N;function dialog(p?:ModalProps|_N,...c:_N[]):_N;
  function span(p?:_S|SpanProps,...c:_N[]):_N;function link(p?:_S|LinkProps,...c:_N[]):_N;
  function safeArea(p?:SafeAreaProps,...c:_N[]):_N;function pullToRefresh(p?:PullToRefreshProps,...c:_N[]):_N;
  function bottomTabBar(p?:BottomTabBarProps,...c:_N[]):_N;function navigationStack(p?:NavigationStackProps,...c:_N[]):_N;
  function canvas(p?:CanvasProps|_N,...c:_N[]):_N;function swipeable(p?:SwipeableProps|_N,...c:_N[]):_N;function selectionGroup(p?:_C|_N,...c:_N[]):_N;function sortable(p?:SortableProps|_N,...c:_N[]):_N;function sortableItem(p?:SortableItemProps|_N,...c:_N[]):_N;
  function errorBoundary(p:{key?:_SN;resetKey?:unknown;render?:()=>_N;children?:_N|(()=>_N);fallback?:(err:unknown,retry:()=>void)=>_N},...c:_N[]):_N;
  function h(t:_S|((p:Record<_S,unknown>)=>_N),p?:Record<_S,unknown>|null,...c:unknown[]):_N;
  function fragment(...c:_N[]):_N[];
}

export interface SheetProps extends CommonProps { open?:_B;edge?:'bottom'|'left'|'right';extent?:_N0;snapPoints?:_N0[];snapIndex?:_N0;dismissOnBackdrop?:_B;dismissOnEscape?:_B;showHandle?:_B;cornerRadius?:_N0;inset?:_N0;topInset?:_N0;backdropBlur?:_N0;backdropColor?:_S;onClose?:Ev<_B>;onSnapChange?:Ev<_N0>; }
export type CanvasPt = [_N0,_N0]|{x:_N0;y:_N0};
export type CanvasPointerEv = {x:_N0;y:_N0;width:_N0;height:_N0;u:_N0;v:_N0;vx:_N0;vy:_N0;hovered:_B};
export interface CanvasLineProps { from?:CanvasPt;to?:CanvasPt;x1?:_N0;y1?:_N0;x2?:_N0;y2?:_N0;color?:_S;colorEnd?:_S;thickness?:_N0;glowColor?:_S;glowPx?:_N0;foreground?:_B; }
export interface CanvasPolylineProps { points?:CanvasPt[]|_N0[];color?:_S;thickness?:_N0;closed?:_B;glowColor?:_S;glowPx?:_N0;foreground?:_B; }
export interface CanvasAreaProps { points?:CanvasPt[]|_N0[];baselineY?:_N0;topColor?:_S;bottomColor?:_S;lineColor?:_S;lineThickness?:_N0;smooth?:_B;foreground?:_B; }
export interface CanvasBezierProps { p0?:CanvasPt;p1?:CanvasPt;p2?:CanvasPt;p3?:CanvasPt;cubic?:_B;color?:_S;colorEnd?:_S;thickness?:_N0;glowColor?:_S;glowPx?:_N0;foreground?:_B; }
export interface CanvasPathProps { d?:_S;path?:_S;offset?:CanvasPt;x?:_N0;y?:_N0;scale?:_N0;fill?:_S;fillEnd?:_S;fillRule?:'nonzero'|'evenodd';stroke?:_S;strokeWidth?:_N0;strokeCap?:'round'|'butt'|'square';strokeJoin?:'round'|'miter'|'bevel';strokeDash?:[_N0,_N0]|_N0;radialGradient?:_B;foreground?:_B; }
export interface CanvasPolygonProps { points?:CanvasPt[]|_N0[];fill?:_S;fillEnd?:_S;stroke?:_S;strokeWidth?:_N0;radialGradient?:_B;foreground?:_B; }
export interface CanvasRingProps { center?:CanvasPt;cx?:_N0;cy?:_N0;radius?:_N0;r?:_N0;thickness?:_N0;startAngle?:_N0;endAngle?:_N0;sweepAngle?:_N0;progress?:_N0;color?:_S;colorEnd?:_S;trackColor?:_S;glowColor?:_S;glowPx?:_N0;roundCaps?:_B;foreground?:_B; }
export interface CanvasRectProps { x?:_N0;y?:_N0;w?:_N0;h?:_N0;width?:_N0;height?:_N0;radius?:_N0;fill?:_S;fillEnd?:_S;borderColor?:_S;borderWidth?:_N0;continuousCorners?:_B;foreground?:_B; }
export interface CanvasCircleProps { center?:CanvasPt;cx?:_N0;cy?:_N0;r?:_N0;radius?:_N0;fill?:_S;stroke?:_S;strokeWidth?:_N0;foreground?:_B; }
export interface CanvasTextProps { x?:_N0;y?:_N0;text?:_S;fontSize?:_N0;color?:_S;font?:'sans'|'mono'|'bold'|'semibold'|'italic';align?:'left'|'center'|'right';alignY?:'top'|'center'|'bottom'|'baseline';maxWidth?:_N0;foreground?:_B; }
export interface CanvasIconProps { x?:_N0;y?:_N0;name?:IconName;iconId?:_N0;size?:_N0;color?:_S;angle?:_N0;foreground?:_B; }
export interface CanvasPaintContext { line(a:CanvasPt|CanvasLineProps,b?:CanvasPt,o?:CanvasLineProps):void;polyline(p:CanvasPt[]|_N0[]|CanvasPolylineProps,o?:CanvasPolylineProps):void;area(p:CanvasPt[]|_N0[]|CanvasAreaProps,o?:CanvasAreaProps):void;bezier(p0:CanvasPt|CanvasBezierProps,p1?:CanvasPt,p2?:CanvasPt,p3?:CanvasPt,o?:CanvasBezierProps):void;path(d:_S|CanvasPathProps,o?:CanvasPathProps):void;polygon(p:CanvasPt[]|_N0[]|CanvasPolygonProps,o?:CanvasPolygonProps):void;ring(c:CanvasPt|CanvasRingProps,r?:_N0,o?:CanvasRingProps):void;rect(x:_N0|CanvasRectProps,y?:_N0,w?:_N0,h?:_N0,o?:CanvasRectProps):void;circle(x:_N0|CanvasCircleProps,y?:_N0,r?:_N0,o?:CanvasCircleProps):void;text(x:_N0|CanvasTextProps,y?:_N0,t?:_S,o?:CanvasTextProps):void;icon(x:_N0|CanvasIconProps,y?:_N0,n?:IconName,o?:CanvasIconProps):void; }
export interface CanvasProps extends Omit<CommonProps, "onClick" | "onHover"> { viewBox?:_S|[_N0,_N0,_N0,_N0];clip?:_B;foreground?:_B;onPaint?:(ctx:CanvasPaintContext,v:{width:_N0;height:_N0;dark:_B})=>void;onClick?:Ev<CanvasPointerEv>;onHover?:Ev<CanvasPointerEv>; }
export type HapticStyle = 'light'|'medium'|'heavy'|'selection'|'success'|'warning'|'error';
export interface MobileInsets { top:_N0;right:_N0;bottom:_N0;left:_N0; }
export interface SafeAreaProps extends CommonProps { edges?:_S;keyboard?:_B; }
export interface PullToRefreshProps extends CommonProps { refreshing?:_B;threshold?:_N0;onRefresh?:Ev<null>; }
export interface BottomTabBarProps extends CommonProps { value?:_SN;onChange?:Ev<_SN>; }
export interface NavigationStackProps extends CommonProps { activeIndex?:_N0;title?:_S;showBack?:_B;actions?:InlayNode;onBack?:Ev<null>; }
export interface RouteLocation { href:_S;pathname:_S;query:URLSearchParams;hash:_S; }
export interface RouteMatch { params:Readonly<Record<_S,_S>>;location:RouteLocation; }
export interface RoutePageProps extends RouteMatch { outlet:InlayNode;children:InlayNode; }
export interface RouterState extends RouteMatch { index:number;canGoBack:boolean;canGoForward:boolean;push(to:_S):boolean;replace(to:_S):boolean;back():boolean;forward():boolean; }
export interface RouterProps extends CommonProps { initialPath?:_S;fallback?:InlayNode; }
export interface RouteProps { path:_S;layout?:_B;title?:_S;focus?:_SN;element?:InlayNode;component?:(p:RoutePageProps)=>InlayNode;render?:(p:RoutePageProps)=>InlayNode;guard?:(m:RouteMatch)=>boolean|string|void;children?:InlayNode; }
/** Controlled: apply onReorder to the model to commit. Without a handler the source is read-only. In a scrolling view, hold before dragging. Alt+arrow reorders within the focused list. */
export interface SortableProps extends Omit<CommonProps, "axis"> { listId?:_S;group?:_S;axis?:'x'|'y'|'grid';onReorder?:Ev<{from:_N0;to:_N0;fromList:_S;toList:_S;item:_S}>; }
export interface SortableItemProps extends CommonProps { itemId?:_S; }
export interface SwipeableProps extends Omit<CommonProps, "axis"> { axis?:'x'|'y'|'both';threshold?:_N0;velocityThreshold?:_N0;maxLeft?:_N0;maxRight?:_N0;minX?:_N0;maxX?:_N0;minY?:_N0;maxY?:_N0;snapPoints?:_N0[];snapIndex?:_N0;snapBack?:_B;dismissOnSwipe?:_B;handoffLayout?:_B;leftBg?:_S;rightBg?:_S;leftLabel?:_S;rightLabel?:_S;leftIcon?:IconName;rightIcon?:IconName;onSwipeLeft?:Ev<_S>;onSwipeRight?:Ev<_S>;onSwipe?:Ev<_S>;onSnapChange?:Ev<_N0>;onDragEnd?:Ev<{x:_N0;y:_N0;vx:_N0;vy:_N0;snapIndex:_N0;direction?:_S}>; }

declare namespace JSX {
  type Element = InlayNode;
  interface ElementChildrenAttribute { children: {}; }
  interface IntrinsicElements {
    Box: _C; Row: _C; Col: _C; Card: _C; Form: FormProps; Text: TextProps; Button: ButtonProps; Input: InputProps; InputGroup: _C;
    Toggle: ToggleProps; Switch: ToggleProps; Checkbox: CheckboxProps; Tabs: TabsProps; Tab: TabProps; Combobox: SelectProps; Select: SelectProps; SelectTrigger: _C; Option: OptionProps;
    Scroll: ScrollProps; Progress: ProgressProps; Slider: SliderProps; Badge: BadgeProps; Divider: _C; Image: ImageProps; Video: VideoProps; Icon: IconProps; Svg: SvgProps; Kbd: KbdProps; Presence: PresenceProps;
    Span: SpanProps; Link: LinkProps; Modal: ModalProps; Dialog: ModalProps; Popover: PopoverProps; Tooltip: TooltipProps; Split: SplitProps; Spacer: _C; Math: MathProps; Diagram: DiagramProps;
    Slot: SlotProps; Portal: PortalProps; Doc: DocProps; CodeEditor: CodeEditorProps; Terminal: TerminalProps; VirtualList: VirtualListProps;
    Table: TableProps; TableHeader: _C; TableRow: TableRowProps; TableCell: TableCellProps; Tree: TreeProps; TreeItem: TreeItemProps;
    Menu: MenuProps; DropdownMenu: MenuProps; MenuItem: MenuItemProps; MenuSeparator: _C; ContextMenu: MenuProps; Avatar: AvatarProps; Toast: ToastProps; Accordion: AccordionProps; Skeleton: SkeletonProps;
    SafeArea: SafeAreaProps; PullToRefresh: PullToRefreshProps; BottomTabBar: BottomTabBarProps; NavigationStack: NavigationStackProps; Router: RouterProps; Route: RouteProps; Outlet: {};
    DockSpace: DockSpaceProps; DockPane: DockPaneProps; Sheet: SheetProps; Swipeable: SwipeableProps; Sortable: SortableProps; SortableItem: SortableItemProps; SelectionGroup: _C; HoverCard: HoverCardProps; RadioGroup: RadioGroupProps; ToggleGroup: ToggleGroupProps; Calendar: CalendarProps; DatePicker: DatePickerProps; TimeField: TimeFieldProps; ColorPicker: ColorPickerProps; ViewZone: { zoneId?: number; children?: _N }; DiffView: DiffViewProps;
    Canvas: CanvasProps; CanvasLine: CanvasLineProps; CanvasPolyline: CanvasPolylineProps; CanvasArea: CanvasAreaProps; CanvasBezier: CanvasBezierProps;
    CanvasPath: CanvasPathProps; CanvasPolygon: CanvasPolygonProps; CanvasRing: CanvasRingProps; CanvasRect: CanvasRectProps; CanvasCircle: CanvasCircleProps; CanvasText: CanvasTextProps; CanvasIcon: CanvasIconProps;
    b: SpanProps; strong: SpanProps; i: SpanProps; em: SpanProps; u: SpanProps; s: SpanProps; del: SpanProps; code: SpanProps; span: SpanProps; a: LinkProps; kbd: KbdProps;
  }
}

// JSX needs separate call signatures to contextually type inline callbacks.
// Keep the wire literal for h() and native tag comparisons.
type _ChoiceTag<W extends string, P> = W & {
  (p: Extract<P, {items:_IndexedChoice[]}>): InlayNode;
  (p: Extract<P, {items?:undefined}>): InlayNode;
};
type _InlayUiApi = typeof ui;
type _InlayJsxIntrinsicElements = JSX.IntrinsicElements;
type _InlayTextEncoder = TextEncoder; type _InlayTextEncoderCtor = typeof TextEncoder;
type _InlayTextDecoder = TextDecoder; type _InlayTextDecoderCtor = typeof TextDecoder;
type _InlayURLSearchParams = URLSearchParams; type _InlayURLSearchParamsCtor = typeof URLSearchParams;
type _InlayURL = URL; type _InlayURLCtor = typeof URL;
type _InlayAbortSignal = AbortSignal;
type _InlayAbortController = AbortController; type _InlayAbortControllerCtor = typeof AbortController;
type _InlayHeaders = Headers; type _InlayHeadersCtor = typeof Headers;
type _InlayResponseBodyReader = ResponseBodyReader;
type _InlayResponse = Response;
type _InlayRequestInit = RequestInit;
type _InlayWebSocket = WebSocket; type _InlayWebSocketCtor = typeof WebSocket;

declare global {
  namespace JSX {
    type Element = InlayNode;
    interface ElementChildrenAttribute { children: {}; }
    interface IntrinsicElements extends _InlayJsxIntrinsicElements {}
  }
  const ui: _InlayUiApi;
  function h(t:_S|((p:Record<_S,unknown>)=>_N),p?:Record<_S,unknown>|null,...c:unknown[]):_N;
  function __jsx(t:unknown,p:Record<_S,unknown>|null,...c:unknown[]):_N;
  function __frag(p?:{children?:unknown},...c:unknown[]):_N[];
  const state:Record<_S,any>;
  function haptic(s?:HapticStyle):void;
  function getSafeArea():MobileInsets;function useSafeArea():MobileInsets;
  function getKeyboardInset():MobileInsets;function useKeyboardInset():MobileInsets;
  function isMobile():_B;function isTouchDensity():_B;
  function useBackHandler(h:()=>_B|void):void;
  function Router(p:RouterProps):InlayNode;function Route(p:RouteProps):InlayNode;function Outlet():InlayNode;function useRouter():RouterState;function useParams():Readonly<Record<_S,_S>>;
  interface SystemPreferences {darkMode:_B;reducedMotion:_B;highContrast:_B;textScale:_N0;layoutDirection:'ltr'|'rtl';locale:_S;}
  interface NumberFormatOptions {locale?:_S;style?:'decimal'|'currency'|'percent';currency?:_S;minimumFractionDigits?:_N0;maximumFractionDigits?:_N0;useGrouping?:_B;}
  interface DateFormatOptions {locale?:_S;dateStyle?:'none'|'short'|'medium'|'long';timeStyle?:'none'|'short'|'medium'|'long';utc?:_B;timeZone?:'UTC'|'GMT'|'local';}
  interface UiStringsDesc {copy?:_S;copied?:_S;selectPlaceholder?:_S;menuLabel?:_S;backLabel?:_S;prevLabel?:_S;nextLabel?:_S;fieldRequired?:_S;fieldTooShort?:_S;fieldTooLong?:_S;formValidationFailed?:_S;noResults?:_S;searchPlaceholder?:_S;closeLabel?:_S;cut?:_S;paste?:_S;selectAll?:_S;undo?:_S;redo?:_S;on?:_S;off?:_S;increase?:_S;decrease?:_S;}
  function getSystemPreferences():SystemPreferences;function useSystemPreferences():SystemPreferences;
  function getLocale():_S;function useLocale():_S;function setLocale(t:_S):_B;
  function getLayoutDirection():'ltr'|'rtl';function useLayoutDirection():'ltr'|'rtl';function setLayoutDirection(d:'ltr'|'rtl'|'auto'):_B;
  function getTextScale():_N0;function useTextScale():_N0;
  function registerMessages(l:_S,m:Record<_S,unknown>|_S):_B;function setFallbackLocale(l:_S|null):_B;
  function t(k:_S,p?:Record<_S,_S|_N0|_B>):_S;function formatNumber(v:_N0,o?:NumberFormatOptions):_S;function formatDate(d:_N0|Date,o?:DateFormatOptions):_S;function setUiStrings(s:UiStringsDesc|null):void;
  function useState<T>(i:T|(()=>T)):[T,(n:T|((p:T)=>T))=>void];
  type SignalText=string|number|null|undefined;
  interface ReadSignal<T> {get():T;peek?():T} interface Signal<T> extends ReadSignal<T> {peek():T;set(value:T):void;map<U>(project:(value:T)=>U):ReadSignal<U>}
  function createSignal<T>(initial:T):Signal<T>;function useSignal<T>(initial:T):Signal<T>;
  function createMemo<T>(read:()=>T):ReadSignal<T>;function createEffect(fn:()=>void|(()=>void)):()=>void;
  function useSignalEffect(fn:()=>void|(()=>void),deps?:readonly unknown[]):void;
  function untrack<T>(fn:()=>T):T;
  interface ShowProps<T=unknown> {when:Reactive<T>;keepMounted?:_B;cls?:_S;fallback?:InlayNode;children?:InlayNode|((value:NonNullable<T>)=>InlayNode)}
  interface ForProps<T=unknown> {each:Reactive<readonly T[]|null|undefined>;fallback?:InlayNode;children:(item:T,index:_N0)=>InlayNode}
  function Show<T>(props:ShowProps<T>):InlayNode;
  function For<T>(props:ForProps<T>):InlayNode;
  /** Return this token from a synchronous event that only updates signals (optional when global state is untouched). */
  function batchSignals(fn:()=>void):symbol;
  function useReducer<S,A>(r:(s:S,a:A)=>S,i:S):[S,(a:A)=>void];function useReducer<S,I,A>(r:(s:S,a:A)=>S,a:I,i:(x:I)=>S):[S,(a:A)=>void];
  function createContext<T>(v:T):Context<T>;function useContext<T>(c:Context<T>):T;function provideContext<T>(c:Context<T>,v:T):void;
  function useRef<T>(v:T):{current:T};function useMemo<T>(fn:()=>T,d?:readonly unknown[]):T;
  function useCallback<T extends (...a:unknown[])=>unknown>(fn:T,d?:readonly unknown[]):T;
  function useEffect(fn:()=>void|(()=>void),d?:readonly unknown[]):void;
  function memo<P extends object>(c:(p:P)=>_N,eq?:(a:P,b:P)=>_B):(p:P)=>_N;
  function action(n:ActionName,p?:unknown):_B;function request<T=unknown>(n:AsyncActionName,p?:unknown):Promise<T>&{cancel():_B};
  const console:_ConsoleApi;const localStorage:_StorageApi;
  function setTimeout(fn:(...a:any[])=>void,ms?:_N0,...a:unknown[]):_N0;function clearTimeout(id:_N0):void;
  function setInterval(fn:(...a:any[])=>void,ms?:_N0,...a:unknown[]):_N0;function clearInterval(id:_N0):void;
  function requestAnimationFrame(fn:(ms:_N0)=>void):_N0;function cancelAnimationFrame(id:_N0):void;
  type TextEncoder = _InlayTextEncoder;const TextEncoder:_InlayTextEncoderCtor;
  type TextDecoder = _InlayTextDecoder;const TextDecoder:_InlayTextDecoderCtor;
  type URLSearchParams = _InlayURLSearchParams;const URLSearchParams:_InlayURLSearchParamsCtor;
  type URL = _InlayURL;const URL:_InlayURLCtor;
  type AbortSignal = _InlayAbortSignal;
  type AbortController = _InlayAbortController;const AbortController:_InlayAbortControllerCtor;
  type Headers = _InlayHeaders;const Headers:_InlayHeadersCtor;
  type ResponseBodyReader = _InlayResponseBodyReader;
  type Response = _InlayResponse;
  type RequestInit = _InlayRequestInit;
  type WebSocket = _InlayWebSocket;const WebSocket:_InlayWebSocketCtor;
  function fetch(url:_S|URL,init?:RequestInit):Promise<Response>;
  const crypto:{randomUUID():_S;getRandomValues<T extends ArrayBufferView>(array:T):T};const performance:{now():_N0};
  function ErrorBoundary(p:{key?:_SN;resetKey?:unknown;render?:()=>_N;children?:_N|(()=>_N);fallback?:(err:unknown,retry:()=>void)=>_N}):_N;
  function btoa(d:_S):_S;function atob(d:_S):_S;function queueMicrotask(fn:()=>void):void;function structuredClone<T>(v:T):T;
  function openFileDialog(o?:_FileDlgOpts):_FileDlgRes;function openFolderDialog(o?:{defaultLocation?:_S;multiple?:_B}):Promise<{cancelled:_B;error:_B;paths:_S[]}>;function saveFileDialog(o?:{defaultLocation?:_S;filters?:{name:_S;pattern:_S}[]}):_FileDlgRes;
  function registerCommand(d:_CmdDesc):_B;function unregisterCommand(id:_SN):_B;function dispatchCommand(id:_SN):_B;function pushCommandScope(id:_SN):void;function popCommandScope():void;
  function measureElement(id:_SN):_ElemRect;function focusElement(id:_SN):_B;function selectInput(id:_SN,anchorByte:number,cursorByte:number):boolean;function blurElement():void;
  function scrollTo(id:_SN,x:_N0,y:_N0):_B;function scrollToBottom(id:_SN):_B;function scrollIntoView(s:_SN,i:_SN,m?:_N0):_B;
  function clipboardWrite(t:_S):_B;function clipboardRead():_S;function clipboardWriteRich(text:string,html:string):boolean;function clipboardReadHTML():string|null;function clipboardReadImage():{mime:_S;sizeBytes:_N0;base64:_S}|null;
  function fuzzyMatch(p:_S,c:_S):{matched:_B;score:_N0;positions:_N0[]};function openUrl(u:_S):_B;
  function notifyDesktop(t:_S,b?:_S,o?:{tag?:_N0;silent?:_B}):_B;
  function saveDockLayout(id:_SN):_S;function loadDockLayout(id:_SN,j:_S):_B;function detachDockPane(d:_SN,p:_SN):_B;
  function encodeTerminalKey(k:_N0,m?:_N0,a?:_B):_S;function encodeTerminalMouseSgr(b:_N0,c:_N0,r:_N0,m:_N0,p:_B,mv:_B):_S;
  function pushFocusRestorePoint():_B;function popFocusRestorePoint():_N0;function setUiZoom(z:_N0):_N0;function getUiZoom():_N0;
  interface Math { (props: MathProps): InlayNode; }
  const Canvas:((p?:CanvasProps,...c:_N[])=>_N)&{Line:_S;Polyline:_S;Area:_S;Bezier:_S;Path:_S;Polygon:_S;Ring:_S;Rect:_S;Circle:_S;Text:_S;Icon:_S};
}
