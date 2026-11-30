// Shapes of the tests backend's replies and events.
export interface StepResult { line: number; src: string; status: string; detail: string; measured: number | null }
export interface Summary { passed: number; failed: number; aborted: boolean }
export interface TestsStatus { runId: number; running: boolean; results: StepResult[]; summary: Summary | null; script: string }
