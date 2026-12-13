// Available in test entries run by `inlay-dev test`.
declare module "inlay:test" {
  export type Query = string | {id?: string | number; role?: string; text?: string};
  export interface Bounds { x: number; y: number; w: number; h: number; }
  export interface Match {
    found: true; count: number; id: number; role: string; label: string; value: string; bounds: Bounds;
    focused: boolean; selected: boolean; checked: boolean; expanded: boolean; disabled: boolean; invalid: boolean;
  }
  export type Result = Match | {found: false; count: 0};
  export interface Stats {
    /** Native frames advanced by this action. */
    frames: number;
    jsTicks: number; idleJsTicks: number; slowTicks: number; nodeCount: number;
    animations: number; nextTimerMs: number;
    primCount: number; drawCalls: number; layoutMs: number;
  }
  export interface Driver {
    frame(count?: number, dt?: number): Promise<Stats>;
    /** Wait for two frames without active native animations. Future timers do not block. */
    settle(maxFrames?: number): Promise<Stats>;
    find(query?: Query): Promise<Result>;
    get(query: Query): Promise<Match>;
    queryAll(query?: Query): Promise<Match[]>;
    expectInViewport(query: Query): Promise<Bounds>;
    expectActionable(query: Query): Promise<Bounds>;
    move(x: number, y: number): Promise<Stats>;
    hover(query: Query): Promise<Stats>;
    click(query: Query): Promise<Stats>;
    type(query: Query | null, text: string): Promise<Stats>;
    key(name: string, mods?: {ctrl?: boolean; shift?: boolean; alt?: boolean; super?: boolean}): Promise<Stats>;
    scroll(query: Query, dx: number, dy: number, frames?: number): Promise<Stats>;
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
