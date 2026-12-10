struct Label {
    name: &'static str,
}

impl Label {
    fn label(&self) -> &'static str {
        self.name
    }
}

fn main() {
    let a = 'A';
    let bang = '!';
    let esc = '\x1B';
    let nl = '\n';
    let quote = '\'';
    println!("{} {} {}", a, bang, quote);
    let raw = r#"raw "text""#;
    println!("{}", raw);
    let l = Label { name: "hello" };
    println!("{}", l.label());
}
