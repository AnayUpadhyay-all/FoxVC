package main

import (
	"fmt"
	"net/http"
	"os"
)

func main() {
	port := "18904"
	if len(os.Args) > 1 {
		port = os.Args[1]
	}
	http.HandleFunc("/ping", func(w http.ResponseWriter, r *http.Request) {
		w.Write([]byte("pong"))
	})
	http.ListenAndServe(fmt.Sprintf("127.0.0.1:%s", port), nil)
}
