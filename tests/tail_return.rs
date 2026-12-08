struct Counter {
    n: i32,
}

impl Counter {
    fn get(&self) -> i32 {
        self.n
    }
}

fn add(a: i32, b: i32) -> i32 {
    a + b
}

fn pick(x: i32) -> i32 {
    if x > 0 { 1 } else { 2 }
}

fn describe(x: i32) -> i32 {
    match x {
        0 => 10,
        _ => 20,
    }
}

fn nested(x: i32) -> i32 {
    {
        x * 3
    }
}

fn main() {
    let c = Counter { n: 7 };
    println!("{}", add(1, 2));
    println!("{}", pick(5));
    println!("{}", describe(0));
    println!("{}", nested(4));
    println!("{}", c.get());
}
