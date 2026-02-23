public namespace encoding {
	public enum encoding_t {
		UTF8,
		UTF16,
		UTF32,
		ASCII,
		Latin1,
		Default,
	}

	public func static detect_encoding(bytes: byte[]) -> encoding_t;
    
    public func static convert(text: string, from: encoding_t, to: encoding_t) -> string;
	
    public func static count_characters(string text) -> uint64;
}