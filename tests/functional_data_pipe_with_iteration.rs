fn main() {
    let orders = [120, -5, 80, 0, 45, 200];

    let with_shipping: Vec<i32> = orders
        .iter()
        .filter(|&&amount| amount > 0)
        .map(|&amount| amount + 5)
        .collect();
    let total: i32 = with_shipping.iter().sum();

    println!("{with_shipping:?}");
    println!("total: {total}");
}
