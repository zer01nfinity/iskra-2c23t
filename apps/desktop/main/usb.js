// The meter's USB ids, as Electron reports them in the main process.
const OPENSCOPE_VID = 0x2e3c;
const OPENSCOPE_PID = 0x5720;

// The serial chooser's port list spells the ids vendorId/productId (decimal
// strings), the device-permission check vendor_id/product_id (numbers). A
// check on one spelling only left getPorts() empty, so the app never
// connected on its own.
function isOpenScopePort(port) {
  if (!port) return false;
  const vid = parseInt(port.vendorId ?? port.vendor_id ?? '0', 10);
  const pid = parseInt(port.productId ?? port.product_id ?? '0', 10);
  return vid === OPENSCOPE_VID && pid === OPENSCOPE_PID;
}

module.exports = { OPENSCOPE_VID, OPENSCOPE_PID, isOpenScopePort };
