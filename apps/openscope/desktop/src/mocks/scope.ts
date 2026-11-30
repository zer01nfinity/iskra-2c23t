// Fake scope backend for UI work in a browser (see ../mock.ts).
export default async function (req: Record<string, any>): Promise<any> {
  throw `mock scope: ${req.op}`;
}
