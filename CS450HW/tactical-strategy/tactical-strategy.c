#include <math.h>
#include <stdlib.h>
#include <stddef.h>
#include <sys/types.h>
#include <sys/param.h>
#include <float.h>
#include <stdio.h>
#include <string.h>

// Algorithm used: A* with Chebyshev heuristic

typedef ptrdiff_t idx_t;
typedef struct _State {
  size_t x, y;
  size_t cost;
} State;

typedef struct _PQNode {
  idx_t id;
  double priority;
} PQNode;

typedef struct _PriorityQueue {
  size_t cap;
  size_t n;
  PQNode* queue;
} PriorityQueue;

static inline double pqnode_cmp_min(const PQNode* restrict a, const PQNode* restrict b) {
  return a->priority - b->priority;
}

int pq_init(PriorityQueue* pq, size_t cap) {
  if(pq == NULL || cap < 1)
    return -1;
  
  PQNode* queue = malloc(sizeof(*pq->queue) * cap);

  if(queue == NULL)
    return -1;

  *pq = (PriorityQueue) {
    .cap = cap,
    .n = 0,
    .queue = queue
  };

  return 0;
}

int pq_destroy(PriorityQueue* pq) {
  if(pq == NULL)
    return -1;

  free(pq->queue);
  pq->n = 0;

  return 0;
}

int pq_insert(PriorityQueue* pq, double priority, idx_t id) {
  if(pq == NULL)
    return -1;
  
  if(pq->cap <= pq->n) {
    PQNode* new_queue = realloc(pq->queue, pq->cap * 2 * sizeof(*new_queue));
    if(new_queue == NULL)
      return -1;
    
    pq->queue = new_queue;
    pq->cap *= 2;
  }
  
  PQNode tmp = (PQNode){.id = id, .priority = priority};
  
  size_t i = pq->n++;
  
  // Sift-up
  while(i > 0) {
    size_t p = (i - 1) / 2;
    if(pqnode_cmp_min(&tmp, &pq->queue[p]) >= 0)
      break;
    
    pq->queue[i] = pq->queue[p];
    i = p;
  }

  pq->queue[i] = tmp; 
  
  return 0;
}


 int pq_pop(PriorityQueue* pq, double* out_priority, idx_t* out_id) {
  if(pq == NULL || pq->n == 0)
    return -1;

  PQNode top = pq->queue[0];
  if(out_id) *out_id = top.id;
  if(out_priority) *out_priority = top.priority;

  PQNode tmp = pq->queue[--pq->n];

  size_t i = 0;

  // Sift-down
  while(i < (pq->n / 2)) {
    size_t l = 2 * i + 1;
    size_t r = 2 * i + 2;
    
    size_t min = pqnode_cmp_min(&pq->queue[l], &tmp) < 0 ? l : i;
    
    if(r < pq->n) {
      PQNode* cmp = min == l ? &pq->queue[l] : &tmp;
      min = pqnode_cmp_min(&pq->queue[r], cmp) < 0 ? r : min;
    }

    if(min == i) 
      break;

    pq->queue[i] = pq->queue[min];
    i = min; 
  }
  
  pq->queue[i] = tmp;
  
  return 0;
 } 

static inline idx_t flatten(idx_t x, idx_t y, size_t w) {
  return y * w + x;
}
static inline double chebyshev(int x1, int y1, int x2, int y2) {
  return MAX(abs(x1 - x2), abs(y1 - y2));
}

static inline double get_cost(char tile, int is_diagonal) {
  double scale = is_diagonal == 1 ? 1.5 : 1;

  switch(tile) {
    case('2'): return 0;
    case('.'): return scale;
    case(','): return scale * 2;
    case('o'): return scale * 3;
    case('='): return scale * 50;
    default: return -1;
  }
}

void mark_path(char* restrict grid, idx_t* restrict path, idx_t end) {
  idx_t next = path[end];
  while(path[next] != -1) {
    grid[next] = '*';
    next = path[next];
  }
}

// Runs A* to find shortest path from (x_start, y_start) -> (x_end, y_end)
double shortest_path(
    size_t w, 
    size_t h, 
    char* grid, 
    size_t x_start, 
    size_t y_start, 
    size_t x_end, 
    size_t y_end
) {
  double final_cost = -1;
  PriorityQueue pq;
  double*  cost_to = NULL;
  idx_t* pred = NULL;

  cost_to = malloc(sizeof(*cost_to) * w * h);
  pred    = malloc(sizeof(*pred) * w * h);

  if(cost_to == NULL || pred == NULL)
    goto done;

  if(pq_init(&pq, (w * h) / 2) == -1)
    goto done;

  for(size_t i = 0; i < w*h; i++) {
    cost_to[i] = INFINITY;
    pred[i] = -1;
  }

  idx_t start = flatten(x_start, y_start, w);
  idx_t end   = flatten(x_end, y_end, w);

  cost_to[start] = 0;
  pq_insert(&pq, 0, start);

  double cost;
  idx_t u;
  while(pq.n > 0) {
    pq_pop(&pq, &cost, &u);

    if(u == end) break;

    idx_t x = u % w;
    idx_t y = u / w;

    // Outdated state
    if(cost > cost_to[u] + chebyshev(x, y, x_end, y_end)) continue;

    for(idx_t dy = -1; dy <= 1; dy++) {
      for(idx_t dx = -1; dx <= 1; dx++) {
        if(dx == 0 && dy == 0) continue;
      
        idx_t nx = x + dx;
        idx_t ny = y + dy;
          
        // Out of bounds check
        if(nx < 0 || nx >= (idx_t) w || ny < 0 || ny >= (idx_t) h) continue;
        
        idx_t v = flatten(nx, ny, w);
        double curr_cost = get_cost(grid[v], dy != 0 && dx != 0);    

        // Impassable
        if(curr_cost == -1) continue;
        
        if(cost_to[v] > cost_to[u] + curr_cost) {
          cost_to[v] = cost_to[u] + curr_cost;
          pred[v] = u;
          pq_insert(&pq, cost_to[v] + chebyshev(nx, ny, x_end, y_end), v);
        }
      }
    }
  }
  
  if(cost_to[end] != INFINITY) {
    final_cost = cost_to[end];
    mark_path(grid, pred, end);
  }

  pq_destroy(&pq);
done:
  free(cost_to);
  free(pred);
  
  return final_cost;
}

size_t index_of(size_t n, char arr[n], char target) {
  for(size_t i = 0; i < n; i++) {
    if(arr[i] == target)
      return i;
  }

  return n;
}

int main(void) {
  size_t cap = 1;
  size_t n = 0;
  char* grid = malloc(sizeof(*grid) * cap);
  
  size_t w = 0;
  int c;
  while((c = getchar()) != -1) {
    if(c == (int) ' ')
      continue;

    if(c == (int)'\n') {
      w = w == 0 ? n : w;
      continue;
    }

    if(n + 1 >= cap) {
      cap *= 2;
      grid = realloc(grid, sizeof(*grid) * cap);
    }
    
    grid[n++] = (char) c;
  }
  
  size_t h = n / w;
  
  size_t start_idx = index_of(n, grid, '0');
  size_t end_idx   = index_of(n, grid, '2');

  double cost = shortest_path(
     w, h, 
     grid, 
     start_idx % w, 
     start_idx / w, 
     end_idx % w, 
     end_idx / w
     );

  
  for(size_t i = 0; i < n; i++) {
    putchar(grid[i]);
    putchar((i + 1) % w == 0 ? '\n' : ' ');
  }

  printf("Total cost: %.1f\n", cost);
  
  free(grid);

  return 0;
}
