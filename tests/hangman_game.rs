use std::collections::HashSet;
use std::io::{self, Write};
use std::time::{SystemTime, UNIX_EPOCH};

const MAX_STAGES: usize = 6;

const HANGMAN_PICS: [&str; 7] = [
    r#"
      +---+
      |   |
          |
          |
          |
          |
    ========="#,
    r#"
      +---+
      |   |
      O   |
          |
          |
          |
    ========="#,
    r#"
      +---+
      |   |
      O   |
      |   |
          |
          |
    ========="#,
    r#"
      +---+
      |   |
      O   |
     /|   |
          |
          |
    ========="#,
    r#"
      +---+
      |   |
      O   |
     /|\  |
          |
          |
    ========="#,
    r#"
      +---+
      |   |
      O   |
     /|\  |
     /    |
          |
    ========="#,
    r#"
      +---+
      |   |
      O   |
     /|\  |
     / \  |
          |
    ========="#,
];

#[derive(Clone, Copy, PartialEq, Debug)]
enum Difficulty {
    Easy,
    Medium,
    Hard,
}

impl Difficulty {
    fn max_mistakes(&self) -> usize {
        match self {
            Difficulty::Easy => 6,
            Difficulty::Medium => 5,
            Difficulty::Hard => 4,
        }
    }

    fn max_hints(&self) -> usize {
        match self {
            Difficulty::Easy => 2,
            Difficulty::Medium => 1,
            Difficulty::Hard => 0,
        }
    }

    fn score_multiplier(&self) -> u32 {
        match self {
            Difficulty::Easy => 10,
            Difficulty::Medium => 20,
            Difficulty::Hard => 35,
        }
    }

    fn label(&self) -> &'static str {
        match self {
            Difficulty::Easy => "Easy (6 lives, 2 hints)",
            Difficulty::Medium => "Medium (5 lives, 1 hint)",
            Difficulty::Hard => "Hard (4 lives, 0 hints)",
        }
    }
}

struct WordEntry {
    word: &'static str,
    category: &'static str,
    difficulty: Difficulty,
}

const WORD_BANK: &[WordEntry] = &[
    // Easy
    WordEntry { word: "KERNEL", category: "Systems", difficulty: Difficulty::Easy },
    WordEntry { word: "SOCKET", category: "Networking", difficulty: Difficulty::Easy },
    WordEntry { word: "BINARY", category: "Computing", difficulty: Difficulty::Easy },
    WordEntry { word: "DAEMON", category: "Systems", difficulty: Difficulty::Easy },
    WordEntry { word: "SYNTAX", category: "Languages", difficulty: Difficulty::Easy },
    // Medium
    WordEntry { word: "COMPILER", category: "Languages", difficulty: Difficulty::Medium },
    WordEntry { word: "DEADLOCK", category: "Concurrency", difficulty: Difficulty::Medium },
    WordEntry { word: "PROTOCOL", category: "Networking", difficulty: Difficulty::Medium },
    WordEntry { word: "FILESYSTEM", category: "Systems", difficulty: Difficulty::Medium },
    WordEntry { word: "ALLOCATOR", category: "Memory", difficulty: Difficulty::Medium },
    // Hard
    WordEntry { word: "ASYNCHRONOUS", category: "Concurrency", difficulty: Difficulty::Hard },
    WordEntry { word: "POLYMORPHISM", category: "Languages", difficulty: Difficulty::Hard },
    WordEntry { word: "SERIALIZATION", category: "Computing", difficulty: Difficulty::Hard },
    WordEntry { word: "CRYPTOGRAPHY", category: "Security", difficulty: Difficulty::Hard },
    WordEntry { word: "VIRTUALIZATION", category: "Systems", difficulty: Difficulty::Hard },
];

/// Simple Linear Congruential Generator seeded with system time
struct Rng {
    state: u64,
}

impl Rng {
    fn new() -> Self {
        let seed = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos() as u64)
            .unwrap_or(0x5DEECE66D);
        Self { state: seed }
    }

    fn next_usize(&mut self, upper_bound: usize) -> usize {
        self.state = self.state.wrapping_mul(6364136223846793005).wrapping_add(1);
        ((self.state >> 33) as usize) % upper_bound
    }
}

struct GameSession {
    secret: String,
    category: &'static str,
    difficulty: Difficulty,
    guessed: HashSet<char>,
    wrong_words: Vec<String>,
    mistakes: usize,
    hints_used: usize,
    status_msg: String,
}

impl GameSession {
    fn new(entry: &WordEntry) -> Self {
        Self {
            secret: entry.word.to_uppercase(),
            category: entry.category,
            difficulty: entry.difficulty,
            guessed: HashSet::new(),
            wrong_words: Vec::new(),
            mistakes: 0,
            hints_used: 0,
            status_msg: String::from("Type a letter, a full word, or '!' for a hint."),
        }
    }

    fn max_mistakes(&self) -> usize {
        self.difficulty.max_mistakes()
    }

    fn is_won(&self) -> bool {
        self.secret.chars().all(|c| self.guessed.contains(&c))
    }

    fn is_lost(&self) -> bool {
        self.mistakes >= self.max_mistakes()
    }

    fn render_ascii(&self) -> &'static str {
        let max = self.max_mistakes();
        if self.mistakes == 0 {
            HANGMAN_PICS[0]
        } else if self.mistakes >= max {
            HANGMAN_PICS[MAX_STAGES]
        } else {
            let idx = (self.mistakes * MAX_STAGES) / max;
            HANGMAN_PICS[idx.min(MAX_STAGES)]
        }
    }

    fn display(&self, total_score: u32, streak: u32) {
        // Clear screen and move cursor to top-left
        print!("\x1B[2J\x1B[1;1H");

        println!("==========================================");
        println!("  RUST HANGMAN  |  Score: {:<5} Streak: {}", total_score, streak);
        println!("==========================================");
        println!(
            "Category: \x1B[36m{}\x1B[0m  |  Difficulty: {:?}",
            self.category, self.difficulty
        );
        println!("{}", self.render_ascii());
        println!();

        // Render masked word
        print!("Word:  ");
        for ch in self.secret.chars() {
            if self.guessed.contains(&ch) {
                print!("\x1B[32m{}\x1B[0m ", ch);
            } else {
                print!("_ ");
            }
        }
        println!("\n");

        // Render alphabet board
        print!("Letters: ");
        for ch in 'A'..='Z' {
            if self.guessed.contains(&ch) {
                if self.secret.contains(ch) {
                    print!("\x1B[32m{}\x1B[0m ", ch);
                } else {
                    print!("\x1B[90m·\x1B[0m ");
                }
            } else {
                print!("{} ", ch);
            }
        }
        println!("\n");

        if !self.wrong_words.is_empty() {
            println!("Failed Word Guesses: \x1B[31m{}\x1B[0m", self.wrong_words.join(", "));
        }

        let hints_left = self.difficulty.max_hints().saturating_sub(self.hints_used);
        println!(
            "Lives Left: {}/{}  |  Hints Left: {}",
            self.max_mistakes().saturating_sub(self.mistakes),
            self.max_mistakes(),
            hints_left
        );
        println!("------------------------------------------");
        println!("> {}", self.status_msg);
        println!("------------------------------------------");
    }

    fn use_hint(&mut self, rng: &mut Rng) {
        let max_hints = self.difficulty.max_hints();
        if self.hints_used >= max_hints {
            self.status_msg = String::from("\x1B[33mNo hints remaining for this difficulty!\x1B[0m");
            return;
        }

        let unguessed: Vec<char> = self
            .secret
            .chars()
            .filter(|c| !self.guessed.contains(c))
            .collect();

        if let Some(&chosen) = unguessed.get(rng.next_usize(unguessed.len())) {
            self.guessed.insert(chosen);
            self.hints_used += 1;
            self.status_msg = format!("\x1B[36mHint used! Revealed letter '{}'.\x1B[0m", chosen);
        }
    }

    fn process_input(&mut self, raw: &str, rng: &mut Rng) {
        let input = raw.trim().to_uppercase();

        if input.is_empty() {
            self.status_msg = String::from("Please enter a letter, a word, or '!'.");
            return;
        }

        if input == "!" || input == "HINT" {
            self.use_hint(rng);
            return;
        }

        if !input.chars().all(|c| c.is_ascii_alphabetic()) {
            self.status_msg = String::from("\x1B[33mInvalid input: use A-Z characters only.\x1B[0m");
            return;
        }

        if input.len() == 1 {
            let ch = input.chars().next().unwrap();
            if self.guessed.contains(&ch) {
                self.status_msg = format!("\x1B[33mYou already guessed '{}'.\x1B[0m", ch);
            } else {
                self.guessed.insert(ch);
                if self.secret.contains(ch) {
                    let count = self.secret.chars().filter(|&c| c == ch).count();
                    self.status_msg = format!(
                        "\x1B[32mHit! '{}' appears {} time(s).\x1B[0m",
                        ch, count
                    );
                } else {
                    self.mistakes += 1;
                    self.status_msg = format!("\x1B[31mMiss! '{}' is not in the word.\x1B[0m", ch);
                }
            }
        } else {
            // Full-word guess attempt
            if input == self.secret {
                for ch in self.secret.chars() {
                    self.guessed.insert(ch);
                }
                self.status_msg = String::from("\x1B[32mDirect hit! You solved the word!\x1B[0m");
            } else if self.wrong_words.contains(&input) {
                self.status_msg = format!("\x1B[33mYou already tried '{}'.\x1B[0m", input);
            } else {
                self.wrong_words.push(input.clone());
                self.mistakes += 1;
                self.status_msg = format!("\x1B[31m'{}' is not the word! (-1 life)\x1B[0m", input);
            }
        }
    }

    fn calculate_round_score(&self) -> u32 {
        let base = (self.secret.len() as u32) * self.difficulty.score_multiplier();
        let life_bonus = (self.max_mistakes().saturating_sub(self.mistakes) as u32) * 15;
        let hint_penalty = (self.hints_used as u32) * 20;
        (base + life_bonus).saturating_sub(hint_penalty)
    }
}

fn read_line(prompt: &str) -> String {
    print!("{}", prompt);
    io::stdout().flush().expect("Failed to flush stdout");
    let mut buf = String::new();
    io::stdin().read_line(&mut buf).expect("Failed to read stdin");
    buf
}

fn choose_difficulty() -> Difficulty {
    loop {
        println!("\nSelect Difficulty:");
        println!("  1) {}", Difficulty::Easy.label());
        println!("  2) {}", Difficulty::Medium.label());
        println!("  3) {}", Difficulty::Hard.label());

        match read_line("Choice [1-3]: ").trim() {
            "1" => return Difficulty::Easy,
            "2" => return Difficulty::Medium,
            "3" => return Difficulty::Hard,
            _ => println!("Invalid selection. Enter 1, 2, or 3."),
        }
    }
}

fn main() {
    let mut rng = Rng::new();
    let mut total_score: u32 = 0;
    let mut streak: u32 = 0;

    println!("Welcome to Rust Hangman!");

    loop {
        let difficulty = choose_difficulty();
        let pool: Vec<&WordEntry> = WORD_BANK
            .iter()
            .filter(|w| w.difficulty == difficulty)
            .collect();

        let chosen_word = pool[rng.next_usize(pool.len())];
        let mut session = GameSession::new(chosen_word);

        while !session.is_won() && !session.is_lost() {
            session.display(total_score, streak);
            let input = read_line("Guess (letter / full word / '!' for hint): ");
            session.process_input(&input, &mut rng);
        }

        if session.is_won() {
            let round_pts = session.calculate_round_score();
            total_score += round_pts;
            streak += 1;
            session.display(total_score, streak);
            println!(
                "\x1B[32mVICTORY!\x1B[0m Word: {} (+{} pts)",
                session.secret, round_pts
            );
        } else {
            streak = 0;
            session.display(total_score, streak);
            println!(
                "\x1B[31mGAME OVER!\x1B[0m The word was: \x1B[1m{}\x1B[0m",
                session.secret
            );
        }

        let again = read_line("\nPlay another round? [Y/n]: ");
        if again.trim().eq_ignore_ascii_case("n") {
            println!("Final Score: {} | Thanks for playing!", total_score);
            break;
        }
    }
}
