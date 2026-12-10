pub struct Error {
    code: i32,
}

pub struct Stdin {
    fd: i32,
}

pub struct Stdout {
    fd: i32,
}

extern "C" {
    pub fn __nbrust_flush_stdout() -> i32;
    pub fn __nbrust_read_line(data: *mut &str) -> i64;
}

pub fn io_stdin() -> Stdin {
    return Stdin { fd: 0 };
}

pub fn io_stdout() -> Stdout {
    return Stdout { fd: 1 };
}

impl Stdin {
    pub fn read_line(&self, buf: &mut String) -> Result<usize, Error> {
        let n = unsafe { __nbrust_read_line(&mut buf.data) };
        if n < 0 {
            return Result::Err(Error { code: 1 });
        }
        return Result::Ok(n as usize);
    }
}

impl Stdout {
    pub fn flush(&mut self) -> Result<(), Error> {
        let rc = unsafe { __nbrust_flush_stdout() };
        if rc != 0 {
            return Result::Err(Error { code: rc });
        }
        return Result::Ok(());
    }
}
