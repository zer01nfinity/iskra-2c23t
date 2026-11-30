// One command module per UI section; each exposes one command that takes a
// `{op, ...}` request, so sections stay independent of each other.
pub mod generator;
pub mod panel;
pub mod scope;
pub mod system;
pub mod tests;
