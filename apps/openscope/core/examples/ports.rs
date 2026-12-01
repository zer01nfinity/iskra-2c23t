// Lists serial ports with their USB ids and connects to the meter once.
//   cargo run -p openscope-core --example ports
use openscope_core::session::Session;
use openscope_core::transport::serial;

fn main() {
    for p in serial::list() {
        println!("{} {:04x}:{:04x} {:?} openscope={}", p.path, p.vendor_id, p.product_id, p.serial, p.is_openscope());
    }
    let rt = tokio::runtime::Runtime::new().unwrap();
    rt.block_on(async {
        let s = Session::new(tokio::runtime::Handle::current(), false);
        let ok = s.connect().await;
        let st = s.state();
        println!("connect: {ok} idn={:?} err={:?}", st.idn.map(|i| i.version), st.last_error);
        if ok {
            println!("screen? {:?}", s.send("SCREEN?").await);
            println!("meas  {:?}", s.send("MEAS:ALL?").await);
            s.disconnect().await;
        }
    });
}
