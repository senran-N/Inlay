// Available in test entries run by `inlay-dev test`.
declare module "inlay:test" {
  export type Query = string | {id?: string | number; role?: string; text?: string};
  export interface Bounds { x: number; y: number; w: number; h: number; }
  export interface Match {
    found: true; count: number; id: number; role: string; label: string; value: string; bounds: Bounds;
    valueNum?: number; minValue?: number; maxValue?: number;
    focused: boolean; selected: boolean; checked: boolean; mixed: boolean; expanded: boolean; disabled: boolean; busy: boolean; invalid: boolean;
  }
  export type Result = Match | {found: false; count: 0};
  export interface Stats {
    /** Native frames advanced by this action. */
    frames: number;
    /** Activity during this driver action, excluding its async completion. */
    eventCallbacks: number; listRefills: number;
    jsTicks: number; idleJsTicks: number; slowTicks: number; nodeCount: number;
    animations: number; nextTimerMs: number;
    primCount: number; drawCalls: number; layoutMs: number;
  }
  export type AuditCheck = {query: Query; minSize?: number; contrast?: number};
  export type AuditIssue = {query: Query; id?: number; bounds?: Bounds; measured?: number; fix: string;
    code:'missing'|'ambiguous'|'viewport'|'clipped'|'contrast'|'disabled'|'unnamed'|'size'|'blocked'};
  export type RecordedDriver = Pick<Driver, 'click'|'move'|'hover'|'key'|'scroll'|'drag'|'type'|'preedit'|'frame'|'settle'|'expectAudit'>;
  export type ReplayStep = {[K in keyof RecordedDriver]: [K, ...Parameters<RecordedDriver[K]>]}[keyof RecordedDriver];
  /** primary selects Command on Apple platforms and Ctrl elsewhere. */
  export type Modifiers = {shift?: boolean; ctrl?: boolean; alt?: boolean; super?: boolean; primary?: boolean};
  export interface Driver {
    audit(checks: readonly AuditCheck[]): Promise<AuditIssue[]>;
    expectAudit(checks: readonly AuditCheck[]): Promise<void>;
    /** Opt in only for synthetic input: typed text is included in the returned steps. */
    record(fn: (driver: RecordedDriver) => Promise<void>): Promise<ReplayStep[]>;
    replay(steps: readonly ReplayStep[]): Promise<void>;
    frame(count?: number, dt?: number): Promise<Stats>;
    /** Wait for two frames without active native animations. Future timers do not block. */
    settle(maxFrames?: number): Promise<Stats>;
    find(query?: Query): Promise<Result>;
    get(query: Query): Promise<Match>;
    queryAll(query?: Query): Promise<Match[]>;
    expectInViewport(query: Query): Promise<Bounds>;
    expectActionable(query: Query): Promise<Bounds>;
    /** Checks actionable center and both dimensions; defaults to 24 logical px. */
    expectTarget(query: Query, minSize?: number): Promise<Bounds>;
    /** Maximum luminance ratio across whole pixels inside the rendered crop. Use isolated text on a solid background. */
    contrast(query: Query): Promise<number>;
    expectContrast(query: Query, minimum?: number): Promise<number>;
    /** Endpoints measured as fractions of the element bounds, from top left. */
    drag(query: Query, from: [number,number], to: [number,number], steps?: number): Promise<Stats>;
    dragBy(query: Query, dx: number, dy: number, steps?: number): Promise<Stats>;
    move(x: number, y: number): Promise<Stats>;
    hover(query: Query): Promise<Stats>;
    click(query: Query, mods?: Modifiers & {double?: boolean}): Promise<Stats>;
    /** SDL composition before commit; indices count Unicode code points. Empty text cancels. */
    preedit(text: string, start?: number, length?: number): Promise<Stats>;
    type(query: Query | null, text: string): Promise<Stats>;
    key(name: string, mods?: Modifiers): Promise<Stats>;
    scroll(query: Query, dx: number, dy: number, frames?: number): Promise<Stats>;
    /** Replace the test host’s native editor buffer. */
    setEditorText(text: string): Promise<Stats>;
    metric(name: string, value: unknown): Promise<unknown>;
    stats(): Promise<Stats>;
  }
  export function test(name: string, fn: (driver: Driver) => void | Promise<void>): void;
  export function expect(actual: unknown): {
    toBe(expected: unknown): void; toEqual(expected: unknown): void; toContain(expected: unknown): void;
    toBeTruthy(): void; toBeFalsy(): void; toBeGreaterThan(n: number): void; toBeLessThan(n: number): void;
  };
  export const click: Driver["click"], type: Driver["type"], scroll: Driver["scroll"];
  export function findByRole(role: string, text?: string): Promise<Result>;
  export function findByText(text: string): Promise<Result>;
  export function renderTest(view: (state: Record<string, unknown>) => JSX.Element): Promise<Stats>;
}
