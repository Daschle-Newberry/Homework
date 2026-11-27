#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char** argv) {
  char input[2000];

  int wins[2000];
  int n_wins = 0;

  int count = read(STDIN_FILENO, input, 2000);
  
  for(int k = 1; k <= count; k++) {
    int a_block = 0;
    int b_block = 0;

    int a = 0;
    int b = 0;

    for(int i = 0; i < count; i++) {
      if(input[i] == 'A')
        a++;
      else if(input[i] == 'B')
        b++;

      if(a == k) {
        a_block++;
        a = 0;
        b = 0;
      } else if(b == k) {
        b_block++;
        a = 0;
        b = 0;
      }
    }
    
    if(a_block > b_block)
      wins[n_wins++] = k; 

  }
  
  printf("%d\n", n_wins);

  for(int i = 0; i < n_wins; i++) {
    printf("%d ", wins[i]);
  }

  if(n_wins > 0) puts("");

  return 0;
}
