enum Command {
    Quit,
    Move { x: i32, y: i32 },
    Message(String),
}

fn run(cmd: &Command) -> String {
    match cmd {
        Command::Quit => "quitting".to_string(),
        Command::Move { x, y } => format!("moving by ({x}, {y})"),
        Command::Message(text) => format!("saying: {text}"),
    }
}

fn main() {
    let commands = [
        Command::Move { x: 3, y: -2 },
        Command::Message("hello".to_string()),
        Command::Quit,
    ];
    for cmd in &commands {
        println!("{}", run(cmd));
    }
    if let Command::Message(text) = &commands[1] {
        println!("message length: {}", text.len());
    }
}
