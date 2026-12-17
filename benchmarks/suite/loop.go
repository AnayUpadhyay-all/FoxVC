package main

import "fmt"

func main() {
	var sum int64 = 0
	for i := int64(0); i < 10000000; i++ {
		sum += (i * 3) + 1
	}
	fmt.Println(sum)
}
